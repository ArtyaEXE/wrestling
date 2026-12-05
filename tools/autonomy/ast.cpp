/* Emit typed source sites from one compilation database command. Only project and
   generated files are traversed; SDK headers are a separately reported boundary. */
#include <clang-c/Index.h>
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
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

// The entry registry has two spellings: the machine's C API (gsp_native_register_entry / gsp_native_register, looked
// up with gsp_native_find / gsp_native_find_entry) and the game's own table (game/native_entries.h:
// register_native_entry / register_native, looked up with find_native / find_native_entry). Both register the same kind
// of callback, so the analyzer must follow the game's calls too: after the registry moved into the game those are the
// only ones the game sources use. USRs of the game's functions are namespaced and carry their parameter list.
bool is_register_entry(const string &usr)
{
    return usr == "c:@F@gsp_native_register_entry" ||
           usr.rfind("c:@N@wwf@N@game@F@register_native_entry#", 0) == 0;
}

bool is_register(const string &usr)
{
    return usr == "c:@F@gsp_native_register" ||
           usr.rfind("c:@N@wwf@N@game@F@register_native#", 0) == 0;
}

bool is_registry_lookup(const string &usr)
{
    return usr == "c:@F@gsp_native_find" || usr == "c:@F@gsp_native_find_entry" ||
           usr.rfind("c:@N@wwf@N@game@F@find_native#", 0) == 0 ||
           usr.rfind("c:@N@wwf@N@game@F@find_native_entry#", 0) == 0;
}

std::optional<unsigned long long> printed_unsigned_template_argument(CXCursor method)
{
    // libclang indexes these concrete member specializations but its template
    // argument API returns -1 for methods. Read only a single unsigned literal
    // from Clang's rendering of the concrete declaration.
    const auto policy = clang_getCursorPrintingPolicy(method);
    if (!policy) return {};
    const auto declaration = str(clang_getCursorPrettyPrinted(method, policy));
    clang_PrintingPolicy_dispose(policy);
    if (declaration.rfind("template<> ", 0) != 0) return {};
    const auto prefix = " " + name(method) + "<";
    const auto start = declaration.find(prefix);
    if (start == string::npos || start > declaration.find('(')) return {};
    const auto first = declaration.data() + start + prefix.size();
    const auto last = declaration.data() + declaration.size();
    unsigned long long value = 0;
    const auto number = std::from_chars(first, last, value);
    if (number.ec != std::errc{}) return {};
    const auto suffix = declaration.substr(number.ptr - declaration.data());
    if (suffix.rfind("U>(", 0) == 0 || suffix.rfind("UL>(", 0) == 0 || suffix.rfind("ULL>(", 0) == 0)
        return value;
    return {};
}

std::vector<CXCursor> children(CXCursor c) {
    std::vector<CXCursor> v;
    clang_visitChildren(c, [](CXCursor x, CXCursor, CXClientData p) {
        static_cast<std::vector<CXCursor>*>(p)->push_back(x);
        return CXChildVisit_Continue;
    }, &v);
    return v;
}

bool same_declaration(CXCursor left, CXCursor right)
{
    return clang_equalCursors(clang_getCanonicalCursor(left), clang_getCanonicalCursor(right)) != 0;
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
    if (is_register_entry(callee)) return 1;
    if (is_register(callee)) return 2;
    return -1;
}

CXCursor bound_variable(CXCursor expression)
{
    expression = unwrap(expression);
    if (expression.kind == CXCursor_DeclRefExpr && clang_Cursor_isNull(clang_getCursorReferenced(expression))) {
        const auto substituted = children(expression);
        if (substituted.size() == 1) expression = unwrap(substituted.front());
    }
    const auto variable = clang_getCursorReferenced(expression);
    if (expression.kind == CXCursor_DeclRefExpr && variable.kind == CXCursor_VarDecl &&
        clang_Cursor_hasVarDeclGlobalStorage(variable)) return variable;
    return clang_getNullCursor();
}

std::optional<unsigned> array_index(CXCursor expression, CXType type)
{
    const auto value = clang_Cursor_Evaluate(expression);
    if (!value) return {};
    const auto index = clang_EvalResult_getKind(value) == CXEval_Int ? clang_EvalResult_getAsLongLong(value) : -1;
    clang_EvalResult_dispose(value);
    if (index < 0 || index >= clang_getArraySize(clang_getCanonicalType(type))) return {};
    return static_cast<unsigned>(index);
}

string sequence_wake_slot(CXCursor expression)
{
    expression = unwrap(expression);
    if (expression.kind != CXCursor_ArraySubscriptExpr) return {};
    const auto parts = children(expression);
    if (parts.size() != 2) return {};
    const auto array = unwrap(parts[0]);
    const auto field = clang_getCursorReferenced(array);
    const auto key = id(field);
    const bool move = key == "c:@N@wwf@N@game@S@MoveSequence@FI@wakes";
    if (!move && key != "c:@N@wwf@N@game@S@CircleSequence@FI@wakes") return {};
    const auto receiver = children(array);
    string object;
    if (!receiver.empty() && unwrap(receiver.front()).kind != CXCursor_CXXThisExpr) {
        auto sequence = unwrap(receiver.front());
        const auto alias = clang_getCursorReferenced(sequence);
        if (sequence.kind == CXCursor_DeclRefExpr && alias.kind == CXCursor_VarDecl &&
            clang_getCursorType(alias).kind == CXType_LValueReference)
            sequence = unwrap(clang_Cursor_getVarDeclInitializer(alias));
        if (move) {
            const auto member = clang_getCursorReferenced(sequence);
            const auto base = children(sequence);
            if (sequence.kind != CXCursor_MemberRefExpr || name(member) != "sequence" || base.size() != 1) return {};
            sequence = base.front();
        }
        object = id(bound_variable(sequence));
        if (object.empty()) return {};
    }
    const auto index = array_index(parts[1], clang_getCursorType(field));
    if (!index) return {};
    return (move ? "MoveSequence|" : "CircleSequence|") + std::to_string(*index) + '|' + object;
}

struct PowerupWake {
    CXCursor step;
    CXType row;
    std::optional<unsigned> code;
};

std::optional<PowerupWake> powerup_wake(CXCursor expression)
{
    expression = unwrap(expression);
    if (expression.kind != CXCursor_ArraySubscriptExpr) return {};
    const auto slot = children(expression);
    if (slot.size() != 2) return {};
    const auto row = unwrap(slot[0]);
    if (row.kind != CXCursor_ArraySubscriptExpr) return {};
    const auto parts = children(row);
    if (parts.size() != 2) return {};
    const auto table = bound_variable(parts[0]);
    if (id(table) != "c:powerup_codes.cpp@N@wwf@N@game@aN@wakes") return {};
    const auto code = array_index(parts[1], clang_getCursorType(table));
    if (!code && clang_getCursorReferenced(unwrap(parts[1])).kind != CXCursor_ParmDecl) return {};
    return PowerupWake{slot[1], clang_getCursorType(row), code};
}

string powerup_slot(unsigned step, std::optional<unsigned> code)
{
    return "PowerupCodes|" + std::to_string(step) + '|' + (code ? std::to_string(*code) : string{});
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
                   CXCursorKind parent = CXCursor_InvalidFile, bool allow_members = false)
{
    const auto parts = children(expression);
    if (parts.size() == 1 && is_binding_read(parts.front(), binding) &&
        ((allow_members && expression.kind == CXCursor_MemberRefExpr) ||
         (expression.kind == CXCursor_UnaryOperator &&
          clang_getCursorUnaryOperatorKind(expression) == CXUnaryOperator_LNot) ||
         (expression.kind == CXCursor_UnexposedExpr &&
          clang_getCanonicalType(clang_getCursorType(expression)).kind == CXType_Bool))) return true;
    // An assignment expression can expose the pointer itself as an lvalue.
    // Handle discarded assignments and direct if branches only.
    if (writes && (parent == CXCursor_CompoundStmt || parent == CXCursor_IfStmt) &&
        expression.kind == CXCursor_BinaryOperator && parts.size() == 2 &&
        clang_getCursorBinaryOperatorKind(expression) == CXBinaryOperator_Assign &&
        is_binding_read(parts.front(), binding)) {
        if (!callback_uses(parts[1], binding, allow_calls, writes, expression.kind, allow_members)) return false;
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
        if (!callback_uses(child, binding, allow_calls, writes, expression.kind, allow_members)) return false;
    }
    return true;
}

string registry_lookup(CXCursor expression)
{
    expression = unwrap(expression);
    if (expression.kind == CXCursor_CallExpr) {
        const auto key = id(clang_getCursorReferenced(expression));
        if (is_registry_lookup(key)) return key;
    }
    const auto parts = children(expression);
    if (expression.kind == CXCursor_ConditionalOperator && parts.size() == 3) {
        if (unwrap(parts[1]).kind == CXCursor_CXXNullPtrLiteralExpr) return registry_lookup(parts[2]);
        if (unwrap(parts[2]).kind == CXCursor_CXXNullPtrLiteralExpr) return registry_lookup(parts[1]);
    }
    return {};
}

string registry_receiver(CXCursor expression)
{
    expression = unwrap(expression);
    const auto field = clang_getCursorReferenced(expression);
    if (expression.kind != CXCursor_MemberRefExpr || field.kind != CXCursor_FieldDecl ||
        name(field) != "fn" || name(clang_getCursorSemanticParent(field)) != "gsp_native") return {};
    const auto parts = children(expression);
    if (parts.size() != 1) return {};
    const auto object = unwrap(parts.front());
    if (object.kind == CXCursor_CallExpr) return registry_lookup(object);
    if (object.kind != CXCursor_DeclRefExpr) return {};
    const auto variable = clang_getCursorReferenced(object);
    const auto owner = clang_getCursorSemanticParent(variable);
    if (variable.kind != CXCursor_VarDecl || clang_Cursor_hasVarDeclGlobalStorage(variable) != 0 ||
        owner.kind != CXCursor_FunctionDecl ||
        !callback_uses(owner, variable, false, nullptr, CXCursor_InvalidFile, true)) return {};
    return registry_lookup(clang_Cursor_getVarDeclInitializer(variable));
}

string return_provider(CXCursor expression)
{
    expression = unwrap(expression);
    if (expression.kind == CXCursor_DeclRefExpr) {
        const auto declaration = clang_getCursorReferenced(expression);
        const auto type = clang_getCanonicalType(clang_getCursorType(declaration));
        if (declaration.kind == CXCursor_VarDecl && function_pointer(type) &&
            clang_isConstQualifiedType(type) && !clang_isVolatileQualifiedType(type))
            expression = unwrap(clang_Cursor_getVarDeclInitializer(declaration));
    }
    const auto function = clang_getCursorReferenced(expression);
    if (expression.kind == CXCursor_CallExpr && function.kind == CXCursor_FunctionDecl &&
        function_pointer(clang_getCanonicalType(clang_getCursorResultType(function)))) return id(function);
    return {};
}

void return_expressions(CXCursor cursor, std::vector<CXCursor> &expressions)
{
    if (cursor.kind == CXCursor_LambdaExpr || clang_isDeclaration(cursor.kind)) return;
    if (cursor.kind == CXCursor_ReturnStmt) {
        const auto parts = children(cursor);
        expressions.push_back(parts.size() == 1 ? parts.front() : clang_getNullCursor());
        return;
    }
    for (auto child : children(cursor)) return_expressions(child, expressions);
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

bool collect_internal_arguments(CXCursor expression, CXCursor function, unsigned parameter,
                                std::vector<CXCursor> &values)
{
    if (clang_Location_isInSystemHeader(clang_getCursorLocation(expression))) return true;
    if (expression.kind == CXCursor_DeclRefExpr &&
        same_declaration(clang_getCursorReferenced(expression), function)) return false;
    if (expression.kind == CXCursor_OverloadedDeclRef) {
        for (unsigned i = 0; i < clang_getNumOverloadedDecls(expression); ++i)
            if (same_declaration(clang_getOverloadedDecl(expression, i), function)) return false;
    }
    const auto parts = children(expression);
    size_t start = 0;
    if (expression.kind == CXCursor_CallExpr &&
        same_declaration(clang_getCursorReferenced(expression), function)) {
        // For a direct call, skip only the callee expression itself. Arguments
        // may still contain another call or leak the function's address.
        if (parts.empty() || !same_declaration(clang_getCursorReferenced(unwrap(parts.front())), function))
            return false;
        const auto value = clang_Cursor_getArgument(expression, parameter);
        if (clang_Cursor_isNull(value)) return false;
        values.push_back(value);
        start = 1;
    }
    for (size_t i = start; i < parts.size(); ++i)
        if (!collect_internal_arguments(parts[i], function, parameter, values)) return false;
    return true;
}

bool needs_braces(CXType type)
{
    const auto kind = clang_getCanonicalType(type).kind;
    return kind == CXType_Record || kind == CXType_ConstantArray || kind == CXType_IncompleteArray;
}

std::vector<CXCursor> aggregate_fields(CXCursor record, bool explicit_braces = false)
{
    if (record.kind != CXCursor_StructDecl) return {};
    std::vector<CXCursor> fields;
    for (const auto member : children(record)) {
        if (member.kind == CXCursor_CXXBaseSpecifier || member.kind == CXCursor_Constructor) return {};
        if (member.kind != CXCursor_FieldDecl) continue;
        if (!explicit_braces && needs_braces(clang_getCursorType(member))) return {};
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

std::vector<CXCursor> powerup_names(CXCursor expression, CXCursor step, unsigned code)
{
    expression = unwrap(expression);
    const auto op = clang_getCursorReferenced(expression);
    if (expression.kind != CXCursor_CallExpr || name(op) != "operator[]" ||
        clang_Cursor_getNumArguments(expression) != 2 ||
        !is_binding_read(clang_Cursor_getArgument(expression, 1), step)) return {};
    const auto names = unwrap(clang_Cursor_getArgument(expression, 0));
    const auto field = clang_getCursorReferenced(names);
    if (names.kind != CXCursor_MemberRefExpr || name(field) != "wakes" ||
        !standard_type(clang_getCanonicalType(clang_getCursorType(field)), "array")) return {};
    const auto parts = children(names);
    if (parts.size() != 1) return {};
    const auto definition = clang_getCursorReferenced(unwrap(parts[0]));
    const auto reference = clang_getCanonicalType(clang_getCursorType(definition));
    if (reference.kind != CXType_LValueReference || !clang_isConstQualifiedType(clang_getPointeeType(reference))) return {};
    const auto descriptor = unwrap(clang_Cursor_getVarDeclInitializer(definition));
    const auto operands = children(descriptor);
    if (descriptor.kind != CXCursor_ArraySubscriptExpr || operands.size() != 2 ||
        id(bound_variable(operands[0])) != "c:powerup_codes.cpp@N@wwf@N@game@aN@codes") return {};
    const auto table = clang_getCursorReferenced(unwrap(operands[0]));
    if (array_index(operands[1], clang_getCursorType(table)) != code) return {};
    const auto rows = immutable_array(operands[0]);
    if (code >= rows.size()) return {};
    const auto row = unwrap(rows[code]);
    const auto fields = aggregate_fields(clang_getCursorSemanticParent(field), true);
    const auto values = children(row);
    if (row.kind != CXCursor_InitListExpr || values.size() != fields.size()) return {};
    auto initializer = clang_getNullCursor();
    for (unsigned i = 0; i < fields.size(); ++i) {
        if (needs_braces(clang_getCursorType(fields[i])) && unwrap(values[i]).kind != CXCursor_InitListExpr) return {};
        if (same_declaration(fields[i], field)) initializer = unwrap(values[i]);
    }
    if (initializer.kind != CXCursor_InitListExpr) return {};
    auto names_rows = children(initializer);
    if (names_rows.size() == 1 && unwrap(names_rows[0]).kind == CXCursor_InitListExpr)
        names_rows = children(unwrap(names_rows[0]));
    return names_rows;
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
    std::map<string, std::vector<CXCursor>> internal_arguments;

    const std::vector<CXCursor> &arguments_for(CXCursor parameter)
    {
        const auto key = id(parameter);
        auto [it, inserted] = internal_arguments.try_emplace(key);
        auto &values = it->second;
        if (!inserted || key.empty()) return values;
        const auto function = clang_getCursorSemanticParent(parameter);
        const auto linkage = clang_getCursorLinkage(function);
        if (function.kind != CXCursor_FunctionDecl ||
            (linkage != CXLinkage_Internal && linkage != CXLinkage_UniqueExternal)) return values;
        const auto definition = clang_getCursorDefinition(function);
        if (definition.kind != CXCursor_FunctionDecl || !callback_uses(definition, parameter, true)) return values;
        index_instances();
        for (int i = 0; i < clang_Cursor_getNumArguments(function); ++i) {
            if (!same_declaration(clang_Cursor_getArgument(function, i), parameter)) continue;
            bool complete = collect_internal_arguments(clang_getTranslationUnitCursor(tu), function, i, values);
            for (const auto &[pattern, functions] : instances) {
                for (const auto &[key, instantiated] : functions) {
                    const auto body = clang_getCursorDefinition(instantiated);
                    if (!clang_Cursor_isNull(body) &&
                        !collect_internal_arguments(body, function, i, values)) complete = false;
                }
            }
            if (!complete) values.clear();
            break;
        }
        return values;
    }

    void record_instance(CXCursor function)
    {
        if (function.kind != CXCursor_FunctionDecl && function.kind != CXCursor_CXXMethod &&
            function.kind != CXCursor_Constructor) return;
        if (clang_Location_isInSystemHeader(clang_getCursorLocation(function))) return;
        const auto pattern = clang_getSpecializedCursorTemplate(function);
        if (!clang_Cursor_isNull(pattern))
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
            if (!clang_equalTypes(signature, clang_getCanonicalType(clang_getCursorType(function)))) continue;
            const int count = clang_Cursor_getNumTemplateArguments(function);
            if (count < 0 && function.kind == CXCursor_CXXMethod && clang_CXXMethod_isStatic(function) &&
                arguments.size() == 1 && arguments.front().unsigned_value) {
                const auto value = printed_unsigned_template_argument(function);
                if (!value || *value != static_cast<unsigned long long>(arguments.front().value)) continue;
                if (!clang_Cursor_isNull(match)) return clang_getNullCursor();
                match = function;
                continue;
            }
            if (count != static_cast<int>(arguments.size())) continue;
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
        if (variable.kind == CXCursor_VarDecl) {
            if ((by_reference || (function_pointer(element) && callback_uses(loop[2], variable, true))) &&
                !id(variable).empty()) ranges.emplace(id(variable), RangeBinding{rows});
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
        if (declaration.kind == CXCursor_FunctionDecl ||
            (declaration.kind == CXCursor_CXXMethod && clang_CXXMethod_isStatic(declaration))) {
            const auto key = id(declaration);
            if (key.empty()) return false;
            targets.emplace(key, CallbackTarget{name(declaration), clang_getNullCursor(), declaration});
            return true;
        }
        if (declaration.kind == CXCursor_ParmDecl &&
            function_pointer(clang_getCanonicalType(clang_getCursorType(declaration))))
            return table_targets(arguments_for(declaration), -1, 0, targets, callback, depth);
        if (const auto bound = ranges.find(id(declaration)); bound != ranges.end())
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

std::vector<std::pair<string, string>> powerup_bindings(CXCursor call, CXCursor callback, CXType type,
                                                        CallbackSources &callbacks)
{
    const auto slot = powerup_wake(clang_Cursor_getArgument(call, 0));
    if (!slot || !slot->code) return {};
    callback = unwrap(callback);
    const auto operands = children(callback);
    if (callback.kind != CXCursor_ArraySubscriptExpr || operands.size() != 2) return {};
    const auto step = clang_getCursorReferenced(unwrap(slot->step));
    if (step.kind != CXCursor_VarDecl || !is_binding_read(operands[1], step)) return {};

    // The same step indexes the mutable address and the immutable callback array.
    const auto rows = immutable_array(operands[0]);
    const auto names = powerup_names(clang_Cursor_getArgument(call, 2), step, *slot->code);
    if (static_cast<long long>(rows.size()) != clang_getArraySize(clang_getCanonicalType(slot->row))) return {};
    std::vector<std::pair<string, string>> bindings;
    for (unsigned i = 0; i < rows.size() && i < names.size(); ++i) {
        if (unwrap(names[i]).kind != CXCursor_StringLiteral) break;
        CallbackTargets at_index;
        if (callbacks.resolve(rows[i], at_index, type) && at_index.size() == 1)
            bindings.emplace_back(powerup_slot(i, slot->code), at_index.begin()->first);
    }
    return bindings;
}

// Sources of callback values that are copied into mutable storage. The audit
// joins these typed values to consumers only after checking the storage flow.
struct CallbackOrigin {
    string group;
    CXCursor value;
    CXType type;
};

void append_field(std::vector<CallbackOrigin> &origins, const string &group, CXCursor row, CXType record_type,
                  const string &field_name)
{
    const auto fields = aggregate_fields(clang_getTypeDeclaration(record_type));
    for (size_t i = 0; i < fields.size(); ++i) {
        if (name(fields[i]) != field_name) continue;
        const auto type = clang_getCanonicalType(clang_getCursorType(fields[i]));
        auto value = column_value(row, i, fields.size(), false);
        if (clang_Cursor_isNull(value) && aggregate_initializer(row).kind == CXCursor_InitListExpr &&
            children(aggregate_initializer(row)).size() <= i) {
            const auto defaults = children(fields[i]);
            const auto init = std::find_if(defaults.begin(), defaults.end(),
                                          [](CXCursor c) { return clang_isExpression(c.kind); });
            if (init != defaults.end()) value = *init;
            else return;  // Empty aggregate field is value-initialized to null.
        }
        origins.push_back({group, value, type});
        return;
    }
    origins.push_back({group, clang_getNullCursor(), {}});
}

std::vector<CallbackOrigin> table_origins(CXCursor declaration, const string &source)
{
    const auto n = name(declaration);
    string group, field;
    if (source == "engine/src/game/anim.cpp" && n == "scripts") group = "animation-callbacks", field = "invoke";
    if (source == "engine/src/game/anim.cpp" && n == "kCommands") group = "animation-commands";
    if (source == "engine/src/game/drone.cpp" && n == "bindings") group = "drone-script", field = "tick";
    if (source == "engine/src/game/match_sounds.cpp" && n == "actions") group = "match-sound", field = "play";
    if (source == "engine/src/game/match_sounds.cpp" && n == "animation_sounds") group = "animation-sound", field = "play";
    if (source.rfind("build/", 0) == 0 && fs::path(source).filename() == "moves.inc" && n == "kProgs")
        group = "generated-move", field = "shared_action";
    if (group.empty()) return {};

    const auto type = clang_getCanonicalType(clang_getCursorType(declaration));
    const auto element = clang_getArrayElementType(type);
    const auto initializer = unwrap(clang_Cursor_getVarDeclInitializer(declaration));
    const auto rows = children(initializer);
    if (type.kind != CXType_ConstantArray || initializer.kind != CXCursor_InitListExpr ||
        static_cast<long long>(rows.size()) != clang_getArraySize(type))
        return {{group, clang_getNullCursor(), {}}};

    std::vector<CallbackOrigin> origins;
    for (auto row : rows) {
        if (group == "animation-commands") {
            const auto entry = unwrap(column_value(row, 1, 2, true));
            const auto ctor = clang_getCursorReferenced(entry);
            const auto arity = clang_Cursor_getNumArguments(ctor);
            if (ctor.kind != CXCursor_Constructor || name(clang_getCursorSemanticParent(ctor)) != "CommandEntry" ||
                (arity != 2 && arity != 3)) {
                origins.push_back({group, clang_getNullCursor(), {}});
                continue;
            }
            const auto param = clang_Cursor_getArgument(ctor, 0);
            const auto callback = clang_getCanonicalType(clang_getCursorType(param));
            const auto args = clang_getPointeeType(callback);
            const auto slot = clang_getNumArgTypes(args) == 1 ? "animation-legacy" : "animation-direct";
            origins.push_back({slot, clang_Cursor_getArgument(entry, 0), callback});
        } else {
            append_field(origins, group, row, element, field);
            if (group == "animation-callbacks")
                append_field(origins, "animation-particle", row, element, "spawn");
            if (group == "generated-move")
                append_field(origins, "generated-move-flow", row, element, "flow");
        }
    }
    return origins;
}

std::vector<CallbackOrigin> write_origins(CXCursor c, const std::vector<CXCursor> &children, CXCursor ref,
                                         const string &source, const string &owner)
{
    std::vector<CallbackOrigin> origins;
    auto append = [&](const string &group, CXCursor value, CXType type) {
        origins.push_back({group, value, clang_getCanonicalType(type)});
    };
    if (c.kind == CXCursor_CallExpr) {
        const auto n = name(ref);
        const auto num_args = clang_Cursor_getNumArguments(c);
        if (n == "bind_screen_wipe" && num_args == 5 &&
            id(ref).rfind("c:@N@wwf@N@game@F@bind_screen_wipe#", 0) == 0)
            append("wipe-return", clang_Cursor_getArgument(c, 4), clang_getCursorType(clang_Cursor_getArgument(ref, 4)));
        if (source == "engine/src/core_machine.cpp" && num_args == 2) {
            if (n == "set_input_words" && id(ref).rfind("c:@N@wwf@N@native@F@set_input_words#", 0) == 0)
                append("board-input", clang_Cursor_getArgument(c, 0), clang_getCursorType(clang_Cursor_getArgument(ref, 0)));
        }
        if (source == "engine/src/core_machine.cpp" && n == "operator=" && num_args == 2) {
            const auto lhs = unwrap(clang_Cursor_getArgument(c, 0));
            const auto type = clang_getCanonicalType(clang_getCursorType(lhs));
            if (name(clang_getTypeDeclaration(type)) == "gsp_call_profile" &&
                name(clang_getCursorReferenced(lhs)) == "call_profile") {
                const auto rhs = clang_Cursor_getArgument(c, 1);
                append_field(origins, "profile-record", rhs, type, "record");
            }
        }
    }
    if (c.kind == CXCursor_BinaryOperator && children.size() == 2 &&
        clang_getCursorBinaryOperatorKind(c) == CXBinaryOperator_Assign) {
        const auto lhs = unwrap(children.front());
        const auto member = clang_getCursorReferenced(lhs);
        const auto n = name(member);
        const auto record = name(clang_getCursorSemanticParent(member));
        if (member.kind == CXCursor_FieldDecl && function_pointer(clang_getCanonicalType(clang_getCursorType(member)))) {
            string group;
            if (record == "Machine" && (n == "dma_draw" || n == "sound_byte" || n == "sound_event" || n == "vram_read"))
                group = n;
            if (record == "gsp_block_profile" && (n == "started" || n == "observe")) group = "profile-" + n;
            if (record == "gsp" && n == "trace" && owner != "gsp_reset") group = "cpu-trace";
            if (!group.empty()) append(group, children[1], clang_getCursorType(member));
        }
    }
    return origins;
}

struct Scan {
    fs::path root;
    std::map<CXFile,string> paths;
    std::set<string> aliases;
    CallbackSources callbacks;
    std::set<string> lambda_bodies;
    std::set<string> specialization_bodies;
    bool has_dependent_calls = false;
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

    void walk_lambda_body(CXCursor lambda, const string &key, bool template_pattern = false,
                          bool in_specialization = false)
    {
        const auto body = lambda_body(lambda);
        if (!clang_Cursor_isNull(body) && lambda_bodies.insert(key).second)
            walk(body, "lambda", key, in_specialization, template_pattern);
    }

    void walk_specialization(CXCursor function)
    {
        if ((function.kind != CXCursor_FunctionDecl && function.kind != CXCursor_CXXMethod &&
             function.kind != CXCursor_Constructor) ||
            clang_Cursor_isNull(clang_getSpecializedCursorTemplate(function))) return;
        const auto definition = clang_getCursorDefinition(function);
        if (definition.kind != function.kind) return;
        const auto location = clang_getCursorLocation(definition);
        if (clang_Location_isInSystemHeader(location)) return;
        if (const auto key = id(definition); !key.empty() && specialization_bodies.insert(key).second)
            walk(definition, name(definition), key, true);
    }

    void walk_indexed_specializations()
    {
        if (!has_dependent_calls) return;
        callbacks.index_instances();
        for (const auto &[pattern, concrete] : callbacks.instances)
            for (const auto &[key, function] : concrete) walk_specialization(function);
    }

    void walk(CXCursor c, string owner, string key, bool in_specialization = false, bool template_pattern = false) {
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
        template_pattern |= c.kind == CXCursor_FunctionTemplate || c.kind == CXCursor_ClassTemplate ||
                            c.kind == CXCursor_ClassTemplatePartialSpecialization;
        if (c.kind == CXCursor_LambdaExpr) {
            const auto body_key = id(lambda_call_operator(c));
            if (!body_key.empty()) {
                walk_lambda_body(c, body_key, template_pattern, in_specialization);
                // Capture initializers execute while the closure is created.
                for (auto child : v)
                    if (child.kind != CXCursor_CompoundStmt) walk(child, owner, key, in_specialization, template_pattern);
                return;
            }
        }
        if (c.kind == CXCursor_CXXForRangeStmt) callbacks.bind_range(v);
        if (clang_isDeclaration(c.kind) && (c.kind == CXCursor_FunctionDecl || c.kind == CXCursor_CXXMethod ||
            c.kind == CXCursor_FunctionTemplate || c.kind == CXCursor_Constructor || c.kind == CXCursor_Destructor)) {
            owner = name(c);
            key = id(c);
            if (clang_isCursorDefinition(c)) emit("function-definition", owner);
            if ((is_register_entry(key) || is_register(key)) && clang_isCursorDefinition(c))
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
        if (!template_pattern) {
            const auto origins = c.kind == CXCursor_VarDecl ? table_origins(c, source) :
                                 write_origins(c, v, ref, source, owner);
            for (const auto &origin : origins) {
                CallbackTargets targets;
                const bool complete = function_pointer(origin.type) &&
                                      callbacks.resolve(origin.value, targets, origin.type);
                for (const auto &[target, function] : targets) {
                    emit("callback-source", origin.group, target);
                    if (!clang_Cursor_isNull(function.lambda)) walk_lambda_body(function.lambda, target);
                    walk_specialization(function.function);
                }
                if (!complete) emit("callback-source-open", origin.group);
            }
        }
        if (c.kind == CXCursor_MemberRefExpr && name(clang_getCursorSemanticParent(ref))=="gsp") {
            string n=name(ref);
            if (n=="r") emit("register-file",n);
            else if (n=="pc" || n=="n" || n=="z" || n=="c" || n=="v" || n=="fs" || n=="fe" ||
                     n=="st_rest" || n=="ie") emit("cpu-state",n);
            else emit("other-gsp-member",n);
        }
        if (c.kind==CXCursor_CallExpr) {
            const bool sequence_source = source == "engine/src/game/move_sequence.h" ||
                                         source == "engine/src/game/circle_input.h";
            const bool powerup_source = fs::path(source).filename() == "powerup_codes.cpp";
            // Callback discovery can visit an instantiated lambda before the
            // traversal of its enclosing specialization.
            const bool index_call = !template_pattern && (in_specialization || owner == "lambda");
            if (index_call && clang_Cursor_isNull(ref) && !v.empty()) {
                const auto substituted = substituted_callee(v.front());
                if (substituted.kind == CXCursor_FunctionDecl || substituted.kind == CXCursor_CXXMethod)
                    ref = substituted;
            }
            auto k=ref.kind;
            bool direct=k==CXCursor_FunctionDecl || k==CXCursor_FunctionTemplate || k==CXCursor_CXXMethod ||
                        k==CXCursor_Constructor || k==CXCursor_Destructor || k==CXCursor_ConversionFunction;
            if (k==CXCursor_CXXMethod && clang_CXXMethod_isVirtual(ref)) direct=false;
            if (direct) {
                emit("call", name(ref), id(ref));
                if (index_call) emit("concrete-template-call", name(ref), id(ref));
                if (!template_pattern && (sequence_source || powerup_source) &&
                    id(ref).rfind("c:@N@wwf@N@game@F@sleep#", 0) == 0) {
                    const auto wake_arg = clang_Cursor_getArgument(c, 3);
                    auto slot = sequence_source ? sequence_wake_slot(wake_arg) : string{};
                    if (const auto wake = powerup_source ? powerup_wake(wake_arg) : std::nullopt) {
                        if (const auto step = array_index(wake->step, wake->row)) slot = powerup_slot(*step, wake->code);
                    }
                    if (!slot.empty()) emit("move-wake-request", slot);
                }
            } else if (template_pattern) {
                emit("template-call-pattern", name(ref), id(ref));
                has_dependent_calls = true;
            } else {
                CallbackTargets targets;
                bool complete = false;
                if (!v.empty() && k != CXCursor_CXXMethod) {
                    const auto type = clang_getCanonicalType(clang_getCursorType(v.front()));
                    if (function_pointer(type)) complete = callbacks.resolve(v.front(), targets, type);
                }
                for (const auto &[target, function] : targets) {
                    emit("resolved-indirect-call", function.name, target);
                    if (index_call) emit("concrete-template-call", function.name, target);
                    if (!clang_Cursor_isNull(function.lambda)) walk_lambda_body(function.lambda, target);
                    walk_specialization(function.function);
                }
                if (!complete || targets.empty()) {
                    const auto lookup = v.empty() ? string{} : registry_receiver(v.front());
                    if (!lookup.empty()) emit("registry-indirect-call", name(ref), lookup);
                    else {
                        const auto provider = v.empty() ? string{} : return_provider(v.front());
                        if (!provider.empty()) emit("return-indirect-call", name(ref), provider);
                        else emit("indirect-call", name(ref), id(ref));
                    }
                }
            }
            if (in_specialization && direct) walk_specialization(ref);
            const int argument = registration_argument(c);
            if (argument >= 0 && clang_Cursor_getNumArguments(c) > argument) {
                const auto callback = clang_Cursor_getArgument(c, argument);
                CallbackTargets targets;
                const auto type = clang_getCanonicalType(clang_getCursorType(callback));
                const bool complete = callbacks.resolve(callback, targets, type);
                const bool wake_registration = !template_pattern && is_register_entry(id(ref));
                const auto wake = wake_registration && sequence_source
                    ? sequence_wake_slot(clang_Cursor_getArgument(c, 0)) : string{};
                if (!wake.empty() && (!complete || targets.size() != 1)) emit("move-wake-binding", wake);
                if (wake_registration && powerup_source && complete)
                    for (const auto &[slot, target] : powerup_bindings(c, callback, type, callbacks))
                        emit("move-wake-binding", slot, target);
                for (const auto &[target, function] : targets) {
                    emit("registered-callback", function.name, target);
                    if (!wake.empty()) emit("move-wake-binding", wake, target);
                    if (!clang_Cursor_isNull(function.lambda)) walk_lambda_body(function.lambda, target);
                    walk_specialization(function.function);
                }
                if (!complete) {
                    // A registry wrapper forwards its own callback parameter: the machine's C wrappers into the game's
                    // table and the game's entry wrapper into its timed registration. Follow the parameter the
                    // callback expression actually reads, so a chain of wrappers is resolved without naming each one.
                    const auto parameter = clang_getCursorReferenced(callback);
                    const auto parameter_owner = clang_getCursorSemanticParent(parameter);
                    const bool wrapper_parameter = (is_register_entry(key) || is_register(key)) &&
                                                   !clang_Cursor_isNull(forwarding_wrapper) &&
                                                   parameter.kind == CXCursor_ParmDecl &&
                                                   same_declaration(parameter_owner, forwarding_wrapper);
                    if (wrapper_parameter && is_binding_read(callback, parameter) &&
                        callback_uses(forwarding_wrapper, parameter, false)) {
                        emit("forwarded-registration", name(ref), id(ref));
                    } else {
                        emit("unresolved-registration", name(ref));
                    }
                }
            }
        }
        for (auto child:v) walk(child,owner,key,in_specialization,template_pattern);
        if (c.kind == CXCursor_FunctionDecl && clang_isCursorDefinition(c) && !template_pattern) {
            const auto type = clang_getCanonicalType(clang_getCursorResultType(c));
            if (!function_pointer(type)) return;
            CallbackTargets targets;
            bool complete = false;
            for (auto child : v) {
                if (child.kind != CXCursor_CompoundStmt) continue;
                std::vector<CXCursor> returns;
                return_expressions(child, returns);
                complete = callbacks.table_targets(returns, -1, 0, targets, type, 0);
            }
            for (const auto &[target, function] : targets) {
                emit("returned-callback", function.name, target);
                if (!clang_Cursor_isNull(function.lambda)) walk_lambda_body(function.lambda, target);
                walk_specialization(function.function);
            }
            if (!complete) emit("unresolved-callback-return", owner, key);
        }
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
    if (!errors) {
        for (auto c:children(clang_getTranslationUnitCursor(tu))) scan.walk(c,"<global>","");
        scan.walk_indexed_specializations();
    }
    clang_getInclusions(tu,[](CXFile f,CXSourceLocation*,unsigned,CXClientData p){
        auto path=static_cast<Scan*>(p)->path(f);
        if (!path.empty()) std::printf("%s\t0\t0\t\t\tinclude\t\t\n", path.c_str());
    },&scan);
    clang_disposeTranslationUnit(tu);
    clang_disposeIndex(index);
    return errors ? 1 : 0;
}
