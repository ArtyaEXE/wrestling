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

// Collect candidate functions only when every arm of the expression can be resolved.
// A mutable pointer, parameter, call result or memory load can have other writers.
bool callback_targets(CXCursor expression, std::map<string, string> &targets, unsigned depth = 0)
{
    if (clang_Cursor_isNull(expression) || depth == 32) return false;
    const auto kind = expression.kind;
    if (kind == CXCursor_DeclRefExpr) {
        auto declaration = clang_getCursorReferenced(expression);
        if (declaration.kind == CXCursor_FunctionDecl) {
            const auto key = id(declaration);
            if (key.empty()) return false;
            targets.emplace(key, name(declaration));
            return true;
        }
        auto type = clang_getCanonicalType(clang_getCursorType(declaration));
        if (declaration.kind == CXCursor_VarDecl && type.kind == CXType_Pointer &&
            clang_isConstQualifiedType(type)) {
            auto definition = clang_getCursorDefinition(declaration);
            if (definition.kind == CXCursor_VarDecl)
                return callback_targets(clang_Cursor_getVarDeclInitializer(definition), targets, depth + 1);
        }
        return false;
    }
    const auto operands = children(expression);
    if (kind == CXCursor_ConditionalOperator && operands.size() == 3)
        return callback_targets(operands[1], targets, depth + 1) &&
               callback_targets(operands[2], targets, depth + 1);
    if (operands.size() == 1 &&
        (kind == CXCursor_ParenExpr || kind == CXCursor_UnexposedExpr ||
         (kind == CXCursor_UnaryOperator && clang_getCursorUnaryOperatorKind(expression) == CXUnaryOperator_AddrOf)))
        return callback_targets(operands.front(), targets, depth + 1);
    return false;
}

struct Scan {
    fs::path root;
    std::map<CXFile,string> paths;
    std::set<string> aliases;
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
    void walk(CXCursor c, string owner, string key) {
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
            const auto callee = id(ref);
            int argument = -1;
            if (callee == "c:@F@gsp_native_register_entry") argument = 1;
            if (callee == "c:@F@gsp_native_register") argument = 2;
            if (argument >= 0 && clang_Cursor_getNumArguments(c) > argument) {
                const auto callback = clang_Cursor_getArgument(c, argument);
                std::map<string, string> targets;
                if (callback_targets(callback, targets)) {
                    for (const auto &[target, function] : targets) emit("registered-callback", function, target);
                } else {
                    emit("unresolved-registration", name(ref));
                }
            }
        }
        for (auto child:v) walk(child,owner,key);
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
