/* Emit typed source sites from one compilation database command. Only project and
   generated files are traversed; SDK headers are a separately reported boundary. */
#include <clang-c/Index.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace fs = std::filesystem;
using std::string;

string str(CXString s) {
    const char *p = clang_getCString(s);
    string value = p ? p : "";
    clang_disposeString(s);
    return value;
}
string name(CXCursor c) { return str(clang_getCursorSpelling(c)); }
string id(CXCursor c) { return str(clang_getCursorUSR(clang_getCanonicalCursor(c))); }

std::vector<CXCursor> children(CXCursor c) {
    std::vector<CXCursor> v;
    clang_visitChildren(c, [](CXCursor x, CXCursor, CXClientData p) {
        static_cast<std::vector<CXCursor>*>(p)->push_back(x);
        return CXChildVisit_Continue;
    }, &v);
    return v;
}

CXCursor unwrap(CXCursor expression)
{
    while (expression.kind == CXCursor_ParenExpr || expression.kind == CXCursor_UnexposedExpr) {
        const auto operands = children(expression);
        if (operands.size() != 1) break;
        expression = operands.front();
    }
    return expression;
}

CXCursor lambda_call_operator(CXCursor lambda)
{
    const auto closure = clang_getTypeDeclaration(clang_getCursorType(lambda));
    for (const auto method : children(closure))
        if (method.kind == CXCursor_CXXMethod && name(method) == "operator()") return method;
    return clang_getNullCursor();
}

CXCursor lambda_body(CXCursor lambda)
{
    for (const auto child : children(lambda))
        if (child.kind == CXCursor_CompoundStmt) return child;
    return clang_getNullCursor();
}

CXCursor lambda_expression(CXCursor expression)
{
    expression = unwrap(expression);
    if (expression.kind == CXCursor_LambdaExpr) return expression;
    auto parts = children(expression);
    if (expression.kind == CXCursor_CXXStaticCastExpr) {
        parts.erase(std::remove_if(parts.begin(), parts.end(), [](CXCursor part) {
            return !clang_isExpression(part.kind);
        }), parts.end());
    }
    if (parts.size() != 1) return clang_getNullCursor();
    if (expression.kind == CXCursor_CXXStaticCastExpr ||
        (expression.kind == CXCursor_UnaryOperator &&
         clang_getCursorUnaryOperatorKind(expression) == CXUnaryOperator_Plus))
        return lambda_expression(parts.front());
    if (expression.kind == CXCursor_CallExpr) {
        const auto conversion = clang_getCursorReferenced(expression);
        const auto member = unwrap(parts.front());
        if (conversion.kind == CXCursor_ConversionFunction && member.kind == CXCursor_MemberRefExpr &&
            clang_equalCursors(clang_getCursorReferenced(member), conversion)) {
            const auto receiver = children(member);
            if (receiver.size() == 1) {
                const auto lambda = unwrap(receiver.front());
                if (lambda.kind == CXCursor_LambdaExpr &&
                    clang_equalCursors(clang_getTypeDeclaration(clang_getCursorType(lambda)),
                                       clang_getCursorSemanticParent(conversion))) return lambda;
            }
        }
    }
    return clang_getNullCursor();
}

struct CallbackTarget {
    string name;
    CXCursor lambda = clang_getNullCursor();
    CXCursor function = clang_getNullCursor();
};
using CallbackTargets = std::map<string, CallbackTarget>;

std::vector<CXCursor> immutable_array(CXCursor expression)
{
    expression = unwrap(expression);
    if (expression.kind != CXCursor_DeclRefExpr) return {};
    const auto declaration = clang_getCursorReferenced(expression);
    const auto type = clang_getCanonicalType(clang_getCursorType(declaration));
    if (declaration.kind != CXCursor_VarDecl || type.kind != CXType_ConstantArray) return {};
    const auto element = clang_getArrayElementType(type);
    if (!(clang_isConstQualifiedType(type) || clang_isConstQualifiedType(element)) ||
        clang_isVolatileQualifiedType(type) || clang_isVolatileQualifiedType(element)) return {};
    const auto definition = clang_getCursorDefinition(declaration);
    if (definition.kind != CXCursor_VarDecl) return {};
    const auto initializer = unwrap(clang_Cursor_getVarDeclInitializer(definition));
    if (initializer.kind != CXCursor_InitListExpr) return {};
    const auto rows = children(initializer);
    return static_cast<long long>(rows.size()) == clang_getArraySize(type) ? rows : std::vector<CXCursor>{};
}

struct CallbackSources {
    struct RangeBinding {
        std::vector<CXCursor> rows;
        int column = -1;
        size_t columns = 0;
    };
    std::map<string, RangeBinding> ranges;
    CXIndex index = nullptr;
    CXTranslationUnit tu = nullptr;
    bool indexed = false;
    std::map<string, std::map<string, CXCursor>> instances;

    void record_instance(CXCursor function)
    {
        if (function.kind != CXCursor_FunctionDecl) return;
        const auto pattern = clang_getSpecializedCursorTemplate(function);
        if (pattern.kind == CXCursor_FunctionTemplate)
            instances[id(pattern)].emplace(id(function), function);
    }

    void index_instances()
    {
        if (indexed) return;
        indexed = true;
        IndexerCallbacks hooks{};
        hooks.indexDeclaration = [](CXClientData data, const CXIdxDeclInfo *declaration) {
            static_cast<CallbackSources *>(data)->record_instance(declaration->cursor);
        };
        hooks.indexEntityReference = [](CXClientData data, const CXIdxEntityRefInfo *reference) {
            auto &sources = *static_cast<CallbackSources *>(data);
            sources.record_instance(reference->referencedEntity->cursor);
            // Implicit definitions can surface only as parents of indexed references.
            if (reference->parentEntity) sources.record_instance(reference->parentEntity->cursor);
        };
        const auto action = clang_IndexAction_create(index);
        if (clang_indexTranslationUnit(action, this, &hooks, sizeof hooks,
                                       CXIndexOpt_IndexImplicitTemplateInstantiations, tu))
            instances.clear();
        clang_IndexAction_dispose(action);
    }

    CXCursor integral_instance(CXCursor expression, CXType callback)
    {
        // The syntactic initializer cursor may expose a template name only.
        // Accept one template with a complete, explicit integral argument list.
        const auto parts = children(expression);
        if (parts.size() < 2 || parts.front().kind != CXCursor_OverloadedDeclRef ||
            clang_getNumOverloadedDecls(parts.front()) != 1) return clang_getNullCursor();
        const auto pattern = clang_getOverloadedDecl(parts.front(), 0);
        if (pattern.kind != CXCursor_FunctionTemplate) return clang_getNullCursor();
        std::vector<long long> arguments;
        for (size_t i = 1; i < parts.size(); ++i) {
            const auto value = clang_Cursor_Evaluate(parts[i]);
            if (!value) return clang_getNullCursor();
            const bool integer = clang_EvalResult_getKind(value) == CXEval_Int;
            if (integer) arguments.push_back(clang_EvalResult_getAsLongLong(value));
            clang_EvalResult_dispose(value);
            if (!integer) return clang_getNullCursor();
        }
        index_instances();
        const auto family = instances.find(id(pattern));
        if (family == instances.end()) return clang_getNullCursor();
        const auto signature = clang_getCanonicalType(clang_getPointeeType(callback));
        auto match = clang_getNullCursor();
        for (const auto &[key, function] : family->second) {
            if (!clang_equalTypes(signature, clang_getCanonicalType(clang_getCursorType(function))) ||
                clang_Cursor_getNumTemplateArguments(function) != static_cast<int>(arguments.size())) continue;
            bool same_arguments = true;
            for (unsigned i = 0; i < arguments.size(); ++i) {
                if (clang_Cursor_getTemplateArgumentKind(function, i) != CXTemplateArgumentKind_Integral ||
                    clang_Cursor_getTemplateArgumentValue(function, i) != arguments[i]) same_arguments = false;
            }
            if (!same_arguments) continue;
            if (!clang_Cursor_isNull(match)) return clang_getNullCursor();
            match = function;
        }
        return match;
    }

    void bind_range(const std::vector<CXCursor> &loop)
    {
        if (loop.size() != 3) return;
        const auto variable = loop[0];
        const auto reference = clang_getCanonicalType(clang_getCursorType(variable));
        if (reference.kind != CXType_LValueReference) return;
        const auto element = clang_getPointeeType(reference);
        const auto array = clang_getCanonicalType(clang_getCursorType(unwrap(loop[1])));
        if (array.kind != CXType_ConstantArray || !clang_isConstQualifiedType(element) ||
            !clang_equalTypes(clang_getUnqualifiedType(element),
                              clang_getUnqualifiedType(clang_getArrayElementType(array)))) return;
        const auto rows = immutable_array(loop[1]);
        if (rows.empty()) return;
        if (variable.kind == CXCursor_VarDecl) {
            if (const auto key = id(variable); !key.empty()) ranges.emplace(key, RangeBinding{rows});
            return;
        }
        // libclang exposes the two tuple bindings as children of the unnamed declaration.
        const auto record = clang_getTypeDeclaration(element);
        const auto scope = clang_getCursorSemanticParent(record);
        if (variable.kind != CXCursor_UnexposedDecl || name(record) != "pair" ||
            scope.kind != CXCursor_Namespace || name(scope) != "std") return;
        unsigned column = 0;
        for (auto binding : children(variable)) {
            if (binding.kind != CXCursor_UnexposedDecl || column == 2) break;
            const auto type = clang_getCanonicalType(clang_Type_getTemplateArgumentAsType(element, column));
            if (const auto key = id(binding); !key.empty() && type.kind == CXType_Pointer)
                ranges.emplace(key, RangeBinding{rows, static_cast<int>(column), 2});
            ++column;
        }
    }

    bool table_targets(const std::vector<CXCursor> &rows, int column, size_t columns,
                       CallbackTargets &targets, CXType callback, unsigned depth)
    {
        if (rows.empty()) return false;
        bool complete = true;
        for (auto row : rows) {
            if (column >= 0) {
                row = unwrap(row);
                const auto fields = children(row);
                if (row.kind != CXCursor_InitListExpr || fields.size() != columns) {
                    complete = false;
                    continue;
                }
                row = fields[column];
            }
            // Always inspect the next slot even when one slot has an unresolved initializer.
            if (!resolve(row, targets, callback, depth + 1)) complete = false;
        }
        return complete;
    }

    bool resolve(CXCursor expression, CallbackTargets &targets, CXType callback, unsigned depth = 0);
};

// A mutable pointer, parameter, call result or memory load can have other writers.
bool CallbackSources::resolve(CXCursor expression, CallbackTargets &targets, CXType callback, unsigned depth)
{
    if (clang_Cursor_isNull(expression) || depth == 32) return false;
    expression = unwrap(expression);
    const auto kind = expression.kind;
    if (kind == CXCursor_DeclRefExpr) {
        auto declaration = clang_getCursorReferenced(expression);
        if (declaration.kind == CXCursor_OverloadedDeclRef) declaration = integral_instance(expression, callback);
        if (declaration.kind == CXCursor_FunctionDecl) {
            const auto key = id(declaration);
            if (key.empty()) return false;
            targets.emplace(key, CallbackTarget{name(declaration), clang_getNullCursor(), declaration});
            return true;
        }
        if (const auto bound = ranges.find(id(declaration)); bound != ranges.end() && bound->second.column >= 0)
            return table_targets(bound->second.rows, bound->second.column, bound->second.columns, targets, callback, depth);
        auto type = clang_getCanonicalType(clang_getCursorType(declaration));
        if (declaration.kind == CXCursor_VarDecl && type.kind == CXType_Pointer &&
            clang_isConstQualifiedType(type) && !clang_isVolatileQualifiedType(type)) {
            auto definition = clang_getCursorDefinition(declaration);
            if (definition.kind == CXCursor_VarDecl)
                return resolve(clang_Cursor_getVarDeclInitializer(definition), targets, callback, depth + 1);
        }
        return false;
    }
    if (const auto lambda = lambda_expression(expression); !clang_Cursor_isNull(lambda)) {
        const auto key = id(lambda_call_operator(lambda));
        if (key.empty() || clang_Cursor_isNull(lambda_body(lambda))) return false;
        targets.emplace(key, CallbackTarget{"lambda", lambda});
        return true;
    }
    const auto operands = children(expression);
    if (kind == CXCursor_ConditionalOperator && operands.size() == 3) {
        // Preserve the all-or-unknown rule for conditionals.
        CallbackTargets alternatives;
        if (!resolve(operands[1], alternatives, callback, depth + 1) ||
            !resolve(operands[2], alternatives, callback, depth + 1)) return false;
        targets.insert(alternatives.begin(), alternatives.end());
        return true;
    }
    if (kind == CXCursor_ArraySubscriptExpr && operands.size() == 2) {
        auto rows = immutable_array(operands[0]);
        if (const auto value = clang_Cursor_Evaluate(operands[1])) {
            const auto index = clang_EvalResult_getKind(value) == CXEval_Int ? clang_EvalResult_getAsLongLong(value) : -1;
            clang_EvalResult_dispose(value);
            if (index < 0 || static_cast<size_t>(index) >= rows.size()) return false;
            return resolve(rows[index], targets, callback, depth + 1);
        }
        return table_targets(rows, -1, 0, targets, callback, depth);
    }
    if (kind == CXCursor_MemberRefExpr && operands.size() == 1) {
        auto variable = unwrap(operands.front());
        const auto field = clang_getCursorReferenced(expression);
        if (variable.kind != CXCursor_DeclRefExpr || field.kind != CXCursor_FieldDecl ||
            clang_getCanonicalType(clang_getCursorType(field)).kind != CXType_Pointer ||
            clang_CXXField_isMutable(field)) return false;
        const auto range = ranges.find(id(clang_getCursorReferenced(variable)));
        if (range == ranges.end() || range->second.column >= 0) return false;
        const auto record = clang_getCursorSemanticParent(field);
        if (record.kind != CXCursor_StructDecl) return false;
        size_t columns = 0;
        int column = -1;
        for (auto member : children(record)) {
            if (member.kind == CXCursor_CXXBaseSpecifier || member.kind == CXCursor_Constructor) return false;
            if (member.kind != CXCursor_FieldDecl) continue;
            const auto type = clang_getCanonicalType(clang_getCursorType(member));
            if (type.kind == CXType_Record ||
                type.kind == CXType_ConstantArray || type.kind == CXType_IncompleteArray) return false;
            if (clang_equalCursors(member, field)) column = static_cast<int>(columns);
            ++columns;
        }
        if (column >= 0) return table_targets(range->second.rows, column, columns, targets, callback, depth);
    }
    if (kind == CXCursor_UnaryOperator && operands.size() == 1 &&
        clang_getCursorUnaryOperatorKind(expression) == CXUnaryOperator_AddrOf)
        return resolve(operands.front(), targets, callback, depth + 1);
    return false;
}

struct Scan {
    fs::path root;
    std::map<CXFile,string> paths;
    std::set<string> aliases;
    CallbackSources callbacks;
    std::set<string> lambda_bodies;
    std::set<string> specialization_bodies;
    string path(CXFile file) {
        if (!file) return {};
        auto it = paths.find(file);
        if (it != paths.end()) return it->second;
        fs::path p(str(clang_getFileName(file)));
        string rel = p.lexically_normal().lexically_relative(root).generic_string();
        if (rel.rfind("engine/",0) && rel.rfind("build/",0) && rel.rfind("tools/",0)) rel.clear();
        return paths[file] = rel;
    }
    bool registers(CXCursor c) {
        auto ref = clang_getCursorReferenced(c);
        if (c.kind == CXCursor_MemberRefExpr)
            return name(ref) == "r" && name(clang_getCursorSemanticParent(ref)) == "gsp";
        if (c.kind == CXCursor_DeclRefExpr) return aliases.count(id(ref));
        if (c.kind == CXCursor_UnexposedExpr || c.kind == CXCursor_ParenExpr) {
            auto v = children(c);
            return v.size()==1 && registers(v.front());
        }
        return false;
    }

    void walk_lambda_body(CXCursor lambda, const string &key)
    {
        const auto body = lambda_body(lambda);
        if (!clang_Cursor_isNull(body) && lambda_bodies.insert(key).second) walk(body, "lambda", key);
    }

    void walk_specialization(CXCursor function)
    {
        if (function.kind != CXCursor_FunctionDecl || clang_Cursor_isNull(clang_getSpecializedCursorTemplate(function))) return;
        const auto definition = clang_getCursorDefinition(function);
        if (definition.kind != CXCursor_FunctionDecl) return;
        if (const auto key = id(definition); !key.empty() && specialization_bodies.insert(key).second)
            walk(definition, name(definition), key, true);
    }

    void walk(CXCursor c, string owner, string key, bool in_specialization = false) {
        CXFile file;
        unsigned line, col;
        clang_getExpansionLocation(clang_getCursorLocation(c), &file, &line, &col, nullptr);
        auto source = path(file);
        if (source.empty()) return;
        auto emit = [&](const string &kind,const string &detail,const string &target = "") {
            std::printf("%s\t%u\t%u\t%s\t%s\t%s\t%s\t%s\n",source.c_str(),line,col,
                        owner.c_str(),key.c_str(),kind.c_str(),detail.c_str(),target.c_str());
        };
        auto v = children(c);
        if (c.kind == CXCursor_LambdaExpr) {
            const auto body_key = id(lambda_call_operator(c));
            if (!body_key.empty()) {
                walk_lambda_body(c, body_key);
                // Capture initializers execute while the closure is created.
                for (auto child : v)
                    if (child.kind != CXCursor_CompoundStmt) walk(child, owner, key);
                return;
            }
        }
        if (c.kind == CXCursor_CXXForRangeStmt) callbacks.bind_range(v);
        if (clang_isDeclaration(c.kind) && (c.kind == CXCursor_FunctionDecl || c.kind == CXCursor_CXXMethod ||
            c.kind == CXCursor_FunctionTemplate || c.kind == CXCursor_Constructor || c.kind == CXCursor_Destructor)) {
            owner = name(c);
            key = id(c);
        }
        if (c.kind == CXCursor_VarDecl && !v.empty() && registers(v.back())) aliases.insert(id(c));
        auto type = clang_getCanonicalType(clang_getCursorType(c));
        if (c.kind==CXCursor_VarDecl && (type.kind==CXType_ConstantArray || type.kind==CXType_IncompleteArray))
            emit("array-table",name(c));
        if (c.kind == CXCursor_ArraySubscriptExpr && v.size()==2 && registers(v[0])) {
            auto value = clang_Cursor_Evaluate(v[1]);
            bool constant = value && clang_EvalResult_getKind(value)==CXEval_Int;
            int reg = constant ? clang_EvalResult_getAsInt(value) : -1;
            if (value) clang_EvalResult_dispose(value);
            emit(reg==15 ? "stack-register" : "register-index", constant ? std::to_string(reg) : "dynamic");
        }
        auto ref = clang_getCursorReferenced(c);
        if (c.kind == CXCursor_MemberRefExpr && name(clang_getCursorSemanticParent(ref))=="gsp") {
            string n=name(ref);
            if (n=="r") emit("register-file",n);
            else if (n=="pc" || n=="n" || n=="z" || n=="c" || n=="v" || n=="fs" || n=="fe" ||
                     n=="st_rest" || n=="ie") emit("cpu-state",n);
            else emit("other-gsp-member",n);
        }
        if (c.kind==CXCursor_CallExpr) {
            auto k=ref.kind;
            bool direct=k==CXCursor_FunctionDecl || k==CXCursor_FunctionTemplate || k==CXCursor_CXXMethod ||
                        k==CXCursor_Constructor || k==CXCursor_Destructor || k==CXCursor_ConversionFunction;
            if (k==CXCursor_CXXMethod && clang_CXXMethod_isVirtual(ref)) direct=false;
            emit(direct ? "call" : "indirect-call", name(ref), id(ref));
            if (in_specialization && direct) walk_specialization(ref);
            const auto callee = id(ref);
            int argument = -1;
            if (callee == "c:@F@gsp_native_register_entry") argument = 1;
            if (callee == "c:@F@gsp_native_register") argument = 2;
            if (argument >= 0 && clang_Cursor_getNumArguments(c) > argument) {
                const auto callback = clang_Cursor_getArgument(c, argument);
                CallbackTargets targets;
                const auto type = clang_getCanonicalType(clang_getCursorType(callback));
                const bool complete = callbacks.resolve(callback, targets, type);
                for (const auto &[target, function] : targets) {
                    emit("registered-callback", function.name, target);
                    if (!clang_Cursor_isNull(function.lambda)) walk_lambda_body(function.lambda, target);
                    walk_specialization(function.function);
                }
                if (!complete) emit("unresolved-registration", name(ref));
            }
        }
        for (auto child:v) walk(child,owner,key,in_specialization);
    }
};

int main(int argc,char **argv) {
    if (argc<4) return 2;
    Scan scan{fs::path(argv[1]).lexically_normal()};
    CXIndex index=clang_createIndex(0,0);
    CXTranslationUnit tu=nullptr;
    // argv[2:] is the clang-cl driver and the actual TU's compile arguments.
    std::vector<const char*> args(argv+2,argv+argc);
    auto rc=clang_parseTranslationUnit2FullArgv(index,nullptr,args.data(),int(args.size()),nullptr,0,0,&tu);
    if (rc != CXError_Success) { std::fprintf(stderr,"libclang error %d\n",int(rc)); return 1; }
    scan.callbacks.index = index;
    scan.callbacks.tu = tu;
    bool errors=false;
    for (unsigned i=0;i<clang_getNumDiagnostics(tu);++i) {
        auto d=clang_getDiagnostic(tu,i);
        if (clang_getDiagnosticSeverity(d)>=CXDiagnostic_Error) {
            std::fprintf(stderr,"%s\n",str(clang_formatDiagnostic(d,clang_defaultDiagnosticDisplayOptions())).c_str());
            errors=true;
        }
        clang_disposeDiagnostic(d);
    }
    if (!errors) for (auto c:children(clang_getTranslationUnitCursor(tu))) scan.walk(c,"<global>","");
    clang_getInclusions(tu,[](CXFile f,CXSourceLocation*,unsigned,CXClientData p){
        auto path=static_cast<Scan*>(p)->path(f);
        if (!path.empty()) std::printf("%s\t0\t0\t\t\tinclude\t\t\n", path.c_str());
    },&scan);
    clang_disposeTranslationUnit(tu);
    clang_disposeIndex(index);
    return errors ? 1 : 0;
}
