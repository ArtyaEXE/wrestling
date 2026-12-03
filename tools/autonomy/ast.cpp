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

int registration_argument(CXCursor call)
{
    if (call.kind != CXCursor_CallExpr) return -1;
    const auto callee = id(clang_getCursorReferenced(call));
    if (callee == "c:@F@gsp_native_register_entry") return 1;
    if (callee == "c:@F@gsp_native_register") return 2;
    return -1;
}

bool function_pointer(CXType type)
{
    if (type.kind != CXType_Pointer) return false;
    const auto pointee = clang_getCanonicalType(clang_getPointeeType(type));
    return pointee.kind == CXType_FunctionProto || pointee.kind == CXType_FunctionNoProto;
}

bool is_binding_read(CXCursor expression, CXCursor binding)
{
    expression = unwrap(expression);
    return expression.kind == CXCursor_DeclRefExpr &&
           clang_equalCursors(clang_getCursorReferenced(expression), binding);
}

// Inspect every use of an automatic variable. When writes are requested,
// collect all assignments as an upper bound. Reject aliases and captures.
bool callback_uses(CXCursor expression, CXCursor binding, bool allow_calls, std::vector<CXCursor> *writes = nullptr,
                   CXCursorKind parent = CXCursor_InvalidFile)
{
    const auto parts = children(expression);
    if (parts.size() == 1 && is_binding_read(parts.front(), binding) &&
        ((expression.kind == CXCursor_UnaryOperator &&
          clang_getCursorUnaryOperatorKind(expression) == CXUnaryOperator_LNot) ||
         (expression.kind == CXCursor_UnexposedExpr &&
          clang_getCanonicalType(clang_getCursorType(expression)).kind == CXType_Bool))) return true;
    // An assignment expression can expose the pointer itself as an lvalue.
    // Handle discarded assignments and direct if branches only.
    if (writes && (parent == CXCursor_CompoundStmt || parent == CXCursor_IfStmt) &&
        expression.kind == CXCursor_BinaryOperator && parts.size() == 2 &&
        clang_getCursorBinaryOperatorKind(expression) == CXBinaryOperator_Assign &&
        is_binding_read(parts.front(), binding)) {
        if (!callback_uses(parts[1], binding, allow_calls, writes, expression.kind)) return false;
        writes->push_back(parts[1]);
        return true;
    }
    if (is_binding_read(expression, binding) ||
        (expression.kind == CXCursor_VariableRef &&
         clang_equalCursors(clang_getCursorReferenced(expression), binding))) return false;
    const int argument = registration_argument(expression);
    const auto callback = argument < 0 ? clang_getNullCursor() : clang_Cursor_getArgument(expression, argument);
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto child = parts[i];
        if (!clang_Cursor_isNull(callback) && clang_equalCursors(child, callback) &&
            is_binding_read(child, binding)) continue;
        if (allow_calls && expression.kind == CXCursor_CallExpr && i == 0 &&
            function_pointer(clang_getCanonicalType(clang_getCursorType(child))) &&
            is_binding_read(child, binding)) continue;
        if (!callback_uses(child, binding, allow_calls, writes, expression.kind)) return false;
    }
    return true;
}

CXSourceLocation parameter_use(CXCursor cursor, CXCursor parameter)
{
    if (cursor.kind == CXCursor_DeclRefExpr &&
        clang_equalCursors(clang_getCursorReferenced(cursor), parameter)) return clang_getCursorLocation(cursor);
    for (const auto child : children(cursor)) {
        const auto location = parameter_use(child, parameter);
        if (!clang_equalLocations(location, clang_getNullLocation())) return location;
    }
    return clang_getNullLocation();
}

void references_at(CXCursor cursor, CXSourceLocation location, std::vector<CXCursor> &references)
{
    if (cursor.kind == CXCursor_DeclRefExpr && clang_equalLocations(clang_getCursorLocation(cursor), location)) {
        const auto reference = clang_getCursorReferenced(cursor);
        if (!clang_Cursor_isNull(reference)) references.push_back(reference);
    }
    for (const auto child : children(cursor)) references_at(child, location, references);
}

CXCursor substituted_callee(CXCursor expression)
{
    expression = unwrap(expression);
    const auto reference = clang_getCursorReferenced(expression);
    const bool substitution = expression.kind == CXCursor_DeclRefExpr && clang_Cursor_isNull(reference);
    const bool address = expression.kind == CXCursor_UnaryOperator &&
                         clang_getCursorUnaryOperatorKind(expression) == CXUnaryOperator_AddrOf;
    if (!substitution && !address) return reference;
    const auto operands = children(expression);
    return operands.size() == 1 ? substituted_callee(operands.front()) : clang_getNullCursor();
}

std::vector<CXCursor> aggregate_fields(CXCursor record)
{
    if (record.kind != CXCursor_StructDecl) return {};
    std::vector<CXCursor> fields;
    for (const auto member : children(record)) {
        if (member.kind == CXCursor_CXXBaseSpecifier || member.kind == CXCursor_Constructor) return {};
        if (member.kind != CXCursor_FieldDecl) continue;
        const auto type = clang_getCanonicalType(clang_getCursorType(member));
        if (type.kind == CXType_Record || type.kind == CXType_ConstantArray ||
            type.kind == CXType_IncompleteArray) return {}; // May consume multiple slots with brace elision.
        fields.push_back(member);
    }
    return fields;
}

bool standard_type(CXType type, const char *class_name)
{
    const auto record = clang_getTypeDeclaration(type);
    const auto scope = clang_getCursorSemanticParent(record);
    return scope.kind == CXCursor_Namespace && name(scope) == "std" && name(record) == class_name;
}

CXCursor aggregate_initializer(CXCursor expression)
{
    expression = unwrap(expression);
    const auto reference = clang_getCursorReferenced(expression);
    if (expression.kind == CXCursor_DeclRefExpr && reference.kind == CXCursor_VarDecl &&
        clang_isConstQualifiedType(clang_getCanonicalType(clang_getCursorType(reference)))) {
        const auto definition = clang_getCursorDefinition(reference);
        if (definition.kind == CXCursor_VarDecl)
            return unwrap(clang_Cursor_getVarDeclInitializer(definition));
    }
    if (expression.kind == CXCursor_CallExpr && reference.kind == CXCursor_FunctionDecl) {
        const auto definition = clang_getCursorDefinition(reference);
        if (definition.kind == CXCursor_FunctionDecl) {
            for (const auto child : children(definition)) {
                if (child.kind != CXCursor_CompoundStmt) continue;
                const auto statements = children(child);
                if (statements.size() == 1 && statements[0].kind == CXCursor_ReturnStmt) {
                    const auto values = children(statements[0]);
                    if (values.size() == 1) return unwrap(values.front());
                }
            }
        }
    }
    return expression;
}

CXCursor column_value(CXCursor row, size_t column, size_t columns, bool tuple)
{
    row = aggregate_initializer(row);
    if (row.kind == CXCursor_InitListExpr) {
        const auto fields = children(row);
        if (fields.size() <= columns && column < fields.size()) return fields[column];
    }
    if (tuple && row.kind == CXCursor_CallExpr && clang_getCursorReferenced(row).kind == CXCursor_Constructor &&
        clang_Cursor_getNumArguments(row) == static_cast<int>(columns)) {
        const auto type = clang_getCanonicalType(clang_getCursorType(row));
        if (standard_type(type, "pair") || standard_type(type, "tuple")) return clang_Cursor_getArgument(row, column);
    }
    return clang_getNullCursor();
}

std::vector<CXCursor> initializer_list_rows(CXCursor expression, CXType element)
{
    if (!standard_type(clang_getCanonicalType(clang_getCursorType(expression)), "initializer_list")) return {};
    expression = unwrap(expression);
    if (expression.kind == CXCursor_CXXFunctionalCastExpr) {
        std::vector<CXCursor> operands;
        for (auto child : children(expression))
            if (clang_isExpression(child.kind)) operands.push_back(child);
        if (operands.size() != 1) return {};
        expression = unwrap(operands.front());
    }
    const auto type = clang_getCanonicalType(clang_getCursorType(expression));
    if (expression.kind != CXCursor_InitListExpr || type.kind != CXType_ConstantArray ||
        !clang_equalTypes(clang_getUnqualifiedType(element),
                          clang_getUnqualifiedType(clang_getArrayElementType(type)))) return {};
    const auto rows = children(expression);
    return static_cast<long long>(rows.size()) == clang_getArraySize(type) ? rows : std::vector<CXCursor>{};
}

struct CallbackSources {
    struct RangeBinding {
        std::vector<CXCursor> rows;
        int column = -1;
        size_t columns = 0;
        bool tuple = false;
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

    CXCursor indexed_instance(CXCursor expression, CXType callback)
    {
        // The syntactic initializer cursor may expose a template name only.
        // Require one template with a complete, explicit argument list.
        const auto parts = children(expression);
        if (callback.kind != CXType_Pointer || parts.size() < 2 || parts.front().kind != CXCursor_OverloadedDeclRef ||
            clang_getNumOverloadedDecls(parts.front()) != 1) return clang_getNullCursor();
        const auto pattern = clang_getOverloadedDecl(parts.front(), 0);
        if (pattern.kind != CXCursor_FunctionTemplate) return clang_getNullCursor();
        std::vector<CXCursor> parameters;
        for (const auto parameter : children(pattern)) {
            if (parameter.kind == CXCursor_NonTypeTemplateParameter) parameters.push_back(parameter);
            if (parameter.kind == CXCursor_TemplateTypeParameter ||
                parameter.kind == CXCursor_TemplateTemplateParameter) return clang_getNullCursor();
        }
        if (parameters.size() + 1 != parts.size()) return clang_getNullCursor();
        struct Argument {
            CXCursor function = clang_getNullCursor();
            CXSourceLocation use = clang_getNullLocation();
            long long value = 0;
            bool unsigned_value = false;
        };
        std::vector<Argument> arguments;
        for (size_t i = 0; i < parameters.size(); ++i) {
            auto argument = unwrap(parts[i + 1]);
            auto type = clang_getCanonicalType(clang_getCursorType(parameters[i]));
            Argument resolved;
            if (type.kind == CXType_Pointer) {
                if (argument.kind == CXCursor_UnaryOperator &&
                    clang_getCursorUnaryOperatorKind(argument) == CXUnaryOperator_AddrOf) {
                    const auto operand = children(argument);
                    if (operand.size() == 1) argument = unwrap(operand.front());
                }
                if (argument.kind != CXCursor_DeclRefExpr) return clang_getNullCursor();
                resolved.function = clang_getCursorReferenced(argument);
                if (resolved.function.kind == CXCursor_OverloadedDeclRef)
                    resolved.function = indexed_instance(argument, type);
                if (resolved.function.kind != CXCursor_FunctionDecl) return clang_getNullCursor();
                resolved.use = parameter_use(pattern, parameters[i]);
                if (clang_equalLocations(resolved.use, clang_getNullLocation())) return clang_getNullCursor();
            } else {
                const auto value = clang_Cursor_Evaluate(argument);
                if (!value) return clang_getNullCursor();
                const bool integer = clang_EvalResult_getKind(value) == CXEval_Int;
                if (integer) resolved.value = clang_EvalResult_getAsLongLong(value);
                clang_EvalResult_dispose(value);
                if (!integer) return clang_getNullCursor();
                if (type.kind == CXType_Enum)
                    type = clang_getCanonicalType(clang_getEnumDeclIntegerType(clang_getTypeDeclaration(type)));
                resolved.unsigned_value = type.kind == CXType_Bool || type.kind == CXType_UChar ||
                    type.kind == CXType_Char_U || type.kind == CXType_UShort || type.kind == CXType_UInt ||
                    type.kind == CXType_ULong || type.kind == CXType_ULongLong;
            }
            arguments.push_back(resolved);
        }
        index_instances();
        const auto family = instances.find(id(pattern));
        if (family == instances.end()) return clang_getNullCursor();
        const auto signature = clang_getCanonicalType(clang_getPointeeType(callback));
        auto match = clang_getNullCursor();
        for (const auto &[key, function] : family->second) {
            if (!clang_equalTypes(signature, clang_getCanonicalType(clang_getCursorType(function))) ||
                clang_Cursor_getNumTemplateArguments(function) != static_cast<int>(parts.size() - 1)) continue;
            bool same_arguments = true;
            for (unsigned i = 0; i < arguments.size(); ++i) {
                const auto &argument = arguments[i];
                const auto kind = clang_Cursor_getTemplateArgumentKind(function, i);
                if (argument.function.kind == CXCursor_FunctionDecl) {
                    // Compare the concrete function substituted at the template's
                    // parameter-use token. Avoid relying on compiler mangling syntax.
                    const auto definition = clang_getCursorDefinition(function);
                    std::vector<CXCursor> references;
                    if (kind == CXTemplateArgumentKind_Declaration && definition.kind == CXCursor_FunctionDecl)
                        references_at(definition, argument.use, references);
                    same_arguments = references.size() == 1 &&
                        clang_equalCursors(clang_getCanonicalCursor(references.front()),
                                           clang_getCanonicalCursor(argument.function));
                } else if (kind == CXTemplateArgumentKind_Integral) {
                    const auto value = argument.unsigned_value
                        ? static_cast<long long>(clang_Cursor_getTemplateArgumentUnsignedValue(function, i))
                        : clang_Cursor_getTemplateArgumentValue(function, i);
                    same_arguments = value == argument.value;
                } else {
                    same_arguments = false;
                }
                if (!same_arguments) break;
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
        const bool by_reference = reference.kind == CXType_LValueReference;
        const auto element = by_reference ? clang_getPointeeType(reference) : reference;
        if (by_reference && !clang_isConstQualifiedType(element)) return;
        const auto array = clang_getCanonicalType(clang_getCursorType(unwrap(loop[1])));
        std::vector<CXCursor> rows;
        if (array.kind == CXType_ConstantArray &&
            clang_equalTypes(clang_getUnqualifiedType(element),
                             clang_getUnqualifiedType(clang_getArrayElementType(array))))
            rows = immutable_array(loop[1]);
        if (rows.empty()) rows = initializer_list_rows(loop[1], element);
        if (rows.empty()) return;
        if (variable.kind == CXCursor_VarDecl && by_reference) {
            if (const auto key = id(variable); !key.empty()) ranges.emplace(key, RangeBinding{rows});
            return;
        }
        if (variable.kind != CXCursor_UnexposedDecl) return;
        // libclang exposes the bindings as children of the unnamed declaration.
        const auto record = clang_getTypeDeclaration(element);
        const auto scope = clang_getCursorSemanticParent(record);
        const bool tuple = scope.kind == CXCursor_Namespace && name(scope) == "std" &&
                           (name(record) == "pair" || name(record) == "tuple");
        std::vector<CXCursor> bindings;
        for (auto binding : children(variable)) {
            if (binding.kind != CXCursor_UnexposedDecl) break;
            bindings.push_back(binding);
        }
        const auto fields = tuple ? std::vector<CXCursor>{} : aggregate_fields(record);
        if (!tuple && fields.size() != bindings.size()) return;
        for (unsigned column = 0; column < bindings.size(); ++column) {
            const auto binding = bindings[column];
            const auto declared = tuple ? clang_Type_getTemplateArgumentAsType(element, column)
                                        : clang_getCursorType(fields[column]);
            if (!tuple && clang_CXXField_isMutable(fields[column])) continue;
            const auto kind = clang_getCanonicalType(declared).kind;
            if ((kind != CXType_Pointer && !(by_reference && kind == CXType_Record)) ||
                (!by_reference && !callback_uses(loop[2], binding, true))) continue;
            if (const auto key = id(binding); !key.empty())
                ranges.emplace(key, RangeBinding{rows, static_cast<int>(column), bindings.size(), tuple});
        }
    }

    bool table_targets(const std::vector<CXCursor> &rows, int column, size_t columns,
                       CallbackTargets &targets, CXType callback, unsigned depth, bool tuple = false,
                       bool missing_is_null = false)
    {
        if (rows.empty()) return false;
        bool complete = true;
        for (auto row : rows) {
            if (column >= 0) {
                row = aggregate_initializer(row);
                if (missing_is_null && row.kind == CXCursor_InitListExpr &&
                    children(row).size() <= static_cast<size_t>(column)) continue;
                row = column_value(row, column, columns, tuple);
            }
            // Always inspect the next slot even when one slot has an unresolved initializer.
            if (!resolve(row, targets, callback, depth + 1)) complete = false;
        }
        return complete;
    }

    std::vector<CXCursor> selected_rows(CXCursor expression, unsigned depth = 0) const
    {
        if (depth == 32) return {};
        expression = unwrap(expression);
        if (expression.kind == CXCursor_ArraySubscriptExpr) {
            const auto operands = children(expression);
            if (operands.size() != 2) return {};
            auto rows = immutable_array(operands[0]);
            if (const auto value = clang_Cursor_Evaluate(operands[1])) {
                const auto index = clang_EvalResult_getKind(value) == CXEval_Int
                                   ? clang_EvalResult_getAsLongLong(value) : -1;
                clang_EvalResult_dispose(value);
                if (index < 0 || static_cast<size_t>(index) >= rows.size()) return {};
                return {rows[index]};
            }
            return rows;
        }
        if (expression.kind != CXCursor_DeclRefExpr) return {};
        const auto declaration = clang_getCursorReferenced(expression);
        const auto range = ranges.find(id(declaration));
        if (range != ranges.end()) {
            const auto &binding = range->second;
            if (binding.column < 0) return binding.rows;
            std::vector<CXCursor> rows;
            for (auto row : binding.rows)
                rows.push_back(column_value(row, binding.column, binding.columns, binding.tuple));
            return rows;
        }
        const auto reference = clang_getCanonicalType(clang_getCursorType(declaration));
        if (declaration.kind != CXCursor_VarDecl || reference.kind != CXType_LValueReference) return {};
        const auto type = clang_getPointeeType(reference);
        const auto initializer = unwrap(clang_Cursor_getVarDeclInitializer(declaration));
        if (!clang_isConstQualifiedType(type) || clang_Cursor_isNull(initializer) ||
            !clang_equalTypes(type, clang_getCanonicalType(clang_getCursorType(initializer)))) return {};
        return selected_rows(initializer, depth + 1);
    }

    bool resolve(CXCursor expression, CallbackTargets &targets, CXType callback, unsigned depth = 0);
};

// A mutable pointer, parameter, call result or memory load can have other writers.
bool CallbackSources::resolve(CXCursor expression, CallbackTargets &targets, CXType callback, unsigned depth)
{
    if (clang_Cursor_isNull(expression) || depth == 32) return false;
    expression = unwrap(expression);
    const auto kind = expression.kind;
    if (kind == CXCursor_CXXNullPtrLiteralExpr) return true;
    if (kind == CXCursor_DeclRefExpr) {
        auto declaration = clang_getCursorReferenced(expression);
        if (clang_Cursor_isNull(declaration)) declaration = substituted_callee(expression);
        if (declaration.kind == CXCursor_OverloadedDeclRef) declaration = indexed_instance(expression, callback);
        if (declaration.kind == CXCursor_FunctionDecl) {
            const auto key = id(declaration);
            if (key.empty()) return false;
            targets.emplace(key, CallbackTarget{name(declaration), clang_getNullCursor(), declaration});
            return true;
        }
        if (const auto bound = ranges.find(id(declaration)); bound != ranges.end() && bound->second.column >= 0)
            return table_targets(bound->second.rows, bound->second.column, bound->second.columns,
                                 targets, callback, depth, bound->second.tuple);
        auto type = clang_getCanonicalType(clang_getCursorType(declaration));
        if (declaration.kind == CXCursor_VarDecl && function_pointer(type) && !clang_isVolatileQualifiedType(type)) {
            const auto definition = clang_getCursorDefinition(declaration);
            if (definition.kind != CXCursor_VarDecl) return false;
            const auto initializer = clang_Cursor_getVarDeclInitializer(definition);
            if (clang_Cursor_isNull(initializer)) return false;
            if (clang_isConstQualifiedType(type)) return resolve(initializer, targets, callback, depth + 1);
            const auto owner = clang_getCursorSemanticParent(declaration);
            std::vector<CXCursor> values{initializer};
            if (clang_Cursor_hasVarDeclGlobalStorage(declaration) == 0 && owner.kind == CXCursor_FunctionDecl &&
                callback_uses(owner, declaration, true, &values))
                return table_targets(values, -1, 0, targets, callback, depth);
        }
        return false;
    }
    if (const auto lambda = lambda_expression(expression); !clang_Cursor_isNull(lambda)) {
        const auto key = id(lambda_call_operator(lambda));
        if (key.empty() || clang_Cursor_isNull(lambda_body(lambda))) return false;
        targets.emplace(key, CallbackTarget{"lambda", lambda});
        return true;
    }
    if (kind == CXCursor_CXXStaticCastExpr && callback.kind == CXType_Pointer &&
        clang_equalTypes(callback, clang_getCanonicalType(clang_getCursorType(expression)))) {
        std::vector<CXCursor> values;
        for (auto child : children(expression))
            if (clang_isExpression(child.kind)) values.push_back(child);
        if (values.size() == 1) return resolve(values.front(), targets, callback, depth + 1);
        return false;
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
    if (kind == CXCursor_ArraySubscriptExpr)
        return table_targets(selected_rows(expression), -1, 0, targets, callback, depth);
    if (kind == CXCursor_MemberRefExpr && operands.size() == 1) {
        const auto field = clang_getCursorReferenced(expression);
        if (field.kind != CXCursor_FieldDecl ||
            clang_getCanonicalType(clang_getCursorType(field)).kind != CXType_Pointer ||
            clang_CXXField_isMutable(field)) return false;
        const auto rows = selected_rows(operands.front());
        if (rows.empty()) return false;
        const auto fields = aggregate_fields(clang_getCursorSemanticParent(field));
        const auto field_children = children(field);
        const bool missing_is_null = std::none_of(field_children.begin(), field_children.end(), [](CXCursor child) {
            return clang_isExpression(child.kind);
        });
        for (size_t column = 0; column < fields.size(); ++column)
            if (clang_equalCursors(fields[column], field))
                return table_targets(rows, static_cast<int>(column), fields.size(), targets, callback, depth, false,
                                     missing_is_null);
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
    CXCursor forwarding_wrapper = clang_getNullCursor();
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
            if (key == "c:@F@gsp_native_register_entry" && clang_isCursorDefinition(c))
                forwarding_wrapper = c;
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
            if (in_specialization && clang_Cursor_isNull(ref) && !v.empty()) {
                const auto substituted = substituted_callee(v.front());
                if (substituted.kind == CXCursor_FunctionDecl) ref = substituted;
            }
            auto k=ref.kind;
            bool direct=k==CXCursor_FunctionDecl || k==CXCursor_FunctionTemplate || k==CXCursor_CXXMethod ||
                        k==CXCursor_Constructor || k==CXCursor_Destructor || k==CXCursor_ConversionFunction;
            if (k==CXCursor_CXXMethod && clang_CXXMethod_isVirtual(ref)) direct=false;
            if (direct) {
                emit("call", name(ref), id(ref));
            } else {
                CallbackTargets targets;
                bool complete = false;
                if (!v.empty() && k != CXCursor_CXXMethod) {
                    const auto type = clang_getCanonicalType(clang_getCursorType(v.front()));
                    if (function_pointer(type)) complete = callbacks.resolve(v.front(), targets, type);
                }
                for (const auto &[target, function] : targets) {
                    emit("resolved-indirect-call", function.name, target);
                    if (!clang_Cursor_isNull(function.lambda)) walk_lambda_body(function.lambda, target);
                    walk_specialization(function.function);
                }
                if (!complete || targets.empty()) emit("indirect-call", name(ref), id(ref));
            }
            if (in_specialization && direct) walk_specialization(ref);
            const int argument = registration_argument(c);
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
                if (!complete) {
                    const auto parameter = key == "c:@F@gsp_native_register_entry" && argument == 2 &&
                                           !clang_Cursor_isNull(forwarding_wrapper)
                                           ? clang_Cursor_getArgument(forwarding_wrapper, 1) : clang_getNullCursor();
                    if (!clang_Cursor_isNull(parameter) && is_binding_read(callback, parameter) &&
                        callback_uses(forwarding_wrapper, parameter, false)) {
                        emit("forwarded-registration", name(ref), id(ref));
                    } else {
                        emit("unresolved-registration", name(ref));
                    }
                }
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
