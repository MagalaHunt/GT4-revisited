#include "gt4r/script/adc.h"

#include <cstdio>
#include <cstring>

namespace gt4r::script {

namespace {

constexpr const char* kNames[] = {
    "ARRAY_PUSH", "ASSIGN", "ATTRIBUTE_DEFINE", "ATTRIBUTE_PUSH", "BINARY_ASSIGN_OPERATOR", "BINARY_OPERATOR", "CALL",
    "CLASS_DEFINE", "EVAL", "FLOAT_CONST", "FUNCTION_DEFINE", "IMPORT", "INT_CONST", "JUMP", "JUMP_NOT_ZERO", "JUMP_ZERO",
    "LIST_ASSIGN", "LOCAL_DEFINE", "LOGICAL_AND", "LOGICAL_OR", "METHOD_DEFINE", "MODULE_DEFINE", "NIL_CONST", "NOP", "POP",
    "PRINT", "REQUIRE", "SET_STATE", "STATIC_DEFINE", "STRING_CONST", "STRING_PUSH", "THROW", "TRY_CATCH",
    "UNARY_ASSIGN_OPERATOR", "UNARY_OPERATOR", "UNDEF", "VARIABLE_PUSH", "ATTRIBUTE_EVAL", "VARIABLE_EVAL", "SOURCE_FILE"};

constexpr int kMaxDepth = 32;
constexpr u32 kMaxNames = 64, kMaxInstructions = 1u << 20;

// Where bytecode 7's operands are not shown by the version-5 files, the layouts that can be (Script::parse tries each in
// turn; a wrong one does not read the whole file).
struct Layout {
    bool attribute_flag = false; // ATTRIBUTE_DEFINE has a byte after its name
    enum class Source : u8 { Name, Nothing, Word } source = Source::Name; // what SOURCE_FILE carries
};

struct Reader {
    ByteSpan d;
    size_t o = 0;
    int version = 5;
    Layout layout = {};
    u8 byte() {
        if (o >= d.size()) throw FormatError("ADCH: unexpected end");
        return d[o++];
    }
    u32 word() {
        const u32 v = rd32(d, o); // (throws past the end)
        o += 4;
        return v;
    }
    // A name or string: u16 length, the bytes.
    std::string name() {
        const u32 n = rd16(d, o);
        o += 2;
        if (d.size() - o < n) throw FormatError("ADCH: name past the end");
        std::string s(reinterpret_cast<const char*>(d.data()) + o, n);
        o += n;
        return s;
    }
    std::vector<std::string> names() {
        const u32 n = word();
        if (n > kMaxNames) throw FormatError("ADCH: too many names");
        std::vector<std::string> v;
        for (u32 i = 0; i < n; ++i) v.push_back(name());
        return v;
    }
};

// A block: the source file's name, u32 parameters and their names, u32 variable slots, u32 stack
// entries, u32 instructions, then each instruction: u32 line, u8 opcode, its operands.
Code read_code(Reader& r, int depth) {
    if (depth > kMaxDepth) throw FormatError("ADCH: functions nested too deep");
    Code c;
    c.source = r.name();
    c.parameters = r.names();
    c.variables = r.word(), c.stack = r.word();
    const u32 count = r.word();
    if (count > kMaxInstructions) throw FormatError("ADCH: bad instruction count");
    c.instructions.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        Instruction in;
        in.line = r.word();
        const u8 op = r.byte();
        if (op >= u8(Op::Count) || (op >= u8(Op::AttributeEval) && r.version < 6)) throw FormatError("ADCH: unknown instruction " + std::to_string(op));
        in.op = Op(op);
        switch (in.op) {
        case Op::Assign: case Op::Eval: case Op::NilConst: case Op::Nop: case Op::Pop: case Op::Require: case Op::Throw:
            break;
        case Op::ArrayPush: case Op::Call: case Op::IntConst: case Op::Jump: case Op::JumpNotZero: case Op::JumpZero:
        case Op::ListAssign: case Op::LogicalAnd: case Op::LogicalOr: case Op::Print: case Op::StringPush: case Op::TryCatch:
            in.value = r.word();
            break;
        case Op::BinaryAssignOperator: case Op::BinaryOperator: case Op::StaticDefine: case Op::StringConst:
        case Op::UnaryAssignOperator: case Op::UnaryOperator:
            in.text = r.name();
            break;
        case Op::AttributeEval: case Op::AttributePush: // a name; in bytecode 6 and 7 a list of names (always one, in Gran Turismo 4 Online's)
            if (r.version >= 6) {
                in.symbols = r.names();
                if (!in.symbols.empty()) in.text = in.symbols[0];
            } else {
                in.text = r.name();
            }
            break;
        case Op::AttributeDefine:
            in.text = r.name();
            if (r.layout.attribute_flag) in.value = r.byte();
            break;
        case Op::SourceFile:
            if (r.layout.source == Layout::Source::Name) in.text = r.name();
            else if (r.layout.source == Layout::Source::Word) in.value = r.word();
            break;
        case Op::FloatConst: {
            const u32 bits = r.word();
            std::memcpy(&in.number, &bits, 4);
            break;
        }
        case Op::FunctionDefine: case Op::MethodDefine:
            in.text = r.name();
            in.body = std::make_shared<const Code>(read_code(r, depth + 1));
            break;
        case Op::ClassDefine: // the class's name, then its base's path
            in.text = r.name();
            in.symbols = r.names();
            break;
        case Op::Import: // a module's path, then the name taken from it
            in.symbols = r.names();
            in.text = r.name();
            break;
        case Op::LocalDefine: // a name and its local slot
            in.text = r.name();
            in.value = r.word();
            break;
        case Op::ModuleDefine: case Op::Undef:
            in.symbols = r.names();
            break;
        case Op::SetState:
            in.value = r.byte();
            break;
        case Op::VariableEval: case Op::VariablePush: // a path and its local slot
            in.symbols = r.names();
            in.value = r.word();
            break;
        case Op::Count:
            break;
        }
        c.instructions.push_back(std::move(in));
    }
    return c;
}

} // namespace

const char* op_name(Op op) { return op < Op::Count ? kNames[size_t(op)] : "?"; }

int Script::version_of(ByteSpan d) {
    if (!is_script(d)) return 0;
    int v = 0;
    for (size_t i = 4; i < 7; ++i) {
        if (d[i] < '0' || d[i] > '9') return 0;
        v = v * 10 + (d[i] - '0');
    }
    return v;
}

Script Script::parse(ByteSpan file) {
    Script s;
    s.version = version_of(file);
    if (!s.version) throw FormatError("not an ADCH script");
    if (s.version < 5 || s.version > 7) throw FormatError("ADCH: bytecode version " + std::to_string(s.version) + " is not read");
    if (s.version == 5) {
        Reader r{file, 8};
        s.code = read_code(r, 0);
        if (r.o != file.size()) throw FormatError("ADCH: data after the code");
        return s;
    }
    // Versions 6 and 7: the first layout that reads the whole file. A file with none of the uncertain operands reads with the
    // first; the error of the layout that got furthest says the likeliest cause when none does.
    static const Layout kLayouts[] = {
        {false, Layout::Source::Name},    {true, Layout::Source::Name},    {false, Layout::Source::Nothing},
        {true, Layout::Source::Nothing}, {false, Layout::Source::Word},    {true, Layout::Source::Word}};
    std::string error;
    size_t furthest = 0;
    for (const Layout& layout : kLayouts) {
        Reader r{file, 8, s.version, layout};
        try {
            s.code = read_code(r, 0);
            if (r.o != file.size()) throw FormatError("ADCH: data after the code");
            return s;
        } catch (const FormatError& e) {
            if (error.empty() || r.o > furthest) furthest = r.o, error = e.what();
        }
    }
    throw FormatError(error + " (bytecode version " + std::to_string(s.version) + ", at byte " + std::to_string(furthest) + ")");
}

std::string disassemble(const Code& code, int indent) {
    std::string out;
    const std::string pad(size_t(indent) * 2, ' ');
    char b[96];
    out += pad + "; " + code.source + "  (";
    for (size_t i = 0; i < code.parameters.size(); ++i) out += (i ? ", " : "") + code.parameters[i];
    std::snprintf(b, sizeof b, ")  variables %u, stack %u\n", code.variables, code.stack);
    out += b;
    for (size_t i = 0; i < code.instructions.size(); ++i) {
        const Instruction& in = code.instructions[i];
        std::snprintf(b, sizeof b, "%4zu  %5u  %-22s", i, in.line, op_name(in.op));
        out += pad + b;
        switch (in.op) {
        case Op::FloatConst:
            std::snprintf(b, sizeof b, " %g", double(in.number));
            out += b;
            break;
        case Op::StringConst:
            out += " \"" + in.text + "\"";
            break;
        case Op::Assign: case Op::Eval: case Op::NilConst: case Op::Nop: case Op::Pop: case Op::Require: case Op::Throw:
            break;
        default:
            for (const std::string& s : in.symbols) out += " " + s;
            if (!in.text.empty()) out += (in.symbols.empty() ? " " : " : ") + in.text;
            if ((in.symbols.empty() && in.text.empty()) || in.op == Op::VariablePush || in.op == Op::VariableEval || in.op == Op::LocalDefine) {
                std::snprintf(b, sizeof b, " %u", in.value);
                out += b;
            }
            break;
        }
        out += "\n";
        if (in.body) out += disassemble(*in.body, indent + 2);
    }
    return out;
}

} // namespace gt4r::script
