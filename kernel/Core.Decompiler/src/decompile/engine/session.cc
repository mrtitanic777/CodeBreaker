// decompile/engine/session.cc -- see session.hh. The analysis of one function, the L2 and C it is written as, and the description they
// are made from (its lines: decompiler.cc).
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "decompile/engine/core/cpp/libdecomp.hh"
#include "decompile/engine/core/cpp/sleigh_arch.hh"
#include "decompile/engine/core/cpp/loadimage.hh"
#include "decompile/engine/core/cpp/printc.hh"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
#include <stdexcept>

#include "decompile/engine/governor.hh"
#include "decompile/engine/session.hh"

using namespace ghidra;

namespace {

thread_local unsigned g_max_instructions = 20000;

struct Fact { uint64_t va; std::string name; int pop; std::string model; int result = -1; std::vector<std::string> args;
              bool result_float = false; };   // result_float: `4f`/`8f`, a float or double in ST0 (32-bit x86)   // result: bytes it returns in AX (DX:AX), when known
// (`__cdecl16near_cf`, `__cdecl16far_zf`: a routine that answers in the carry or the zero flag, languages/x86-16.cspec)
bool answersInFlag(const std::string& model) { return model.size() > 3 && (model.compare(model.size() - 3, 3, "_cf") == 0 || model.compare(model.size() - 3, 3, "_zf") == 0); }
struct Span { uint64_t va; std::vector<uint8_t> data; };
// A function's prototype as the describer knows it (`P <hexVA> <result> <args> [noreturn]`),
// for processors whose code does not state it (PowerPC: the arguments are in r3.., nothing in
// the function says how many). Each type is one token, <type>[:name], where <type> is
//   <bytes>[i|u|p|x|f]   a signed or unsigned integer, a pointer to bytes, a value of unknown
//                        type or a float of that many bytes (`4`, `4u`, `4p`, `8x`, `8f`)
//   <Name>               a structure a `T` line defines, by value
//   *<type>              a pointer to one (`*IRP`, `*4u`, `**KTHREAD`)
//   [<count>]<type>      an array (`[16]1u`) -- in a structure's fields
// `void` as the result, `-` for "left to the analysis", `...` (last) for more arguments.
struct ProtoType { std::string spec, name; };
struct Proto {
  bool resultKnown = false, resultVoid = false;
  ProtoType result;
  bool argsKnown = false, varargs = false;
  std::vector<ProtoType> args;
  bool noreturn = false;
};
// A structure (`T <Name> <hexSize> <hexOffset>:<type>:<field> ...`) and a global variable
// (`G <hexVA> <type> <name> [<space>]`): data-types the code does not state, named and laid out as the
// describer knows them. A field or global's <type> is the grammar of ProtoType. <space> names the
// processor's address space the address is in (the Z80's `io`: a port); the data space when absent.
struct FieldDef { int offset; std::string spec, name; };
struct StructDef { std::string name; int size; std::vector<FieldDef> fields; };
struct GlobalDef { uint64_t va; std::string spec, name, space; };
// A call through a pointer (a driver's dispatch table, a callback): what it is passed, as the
// code pushed it -- the callee is not known, so the analysis cannot tell what it takes.
struct CallSite { uint64_t site; uint64_t func; int pop; std::string model; uint64_t callee = 0; };   // (callee: 0 when the line does not name it)
// A switch jump through a table, and the places its table sends to (`J <site> <t>,<t>,...`):
// the describer reads the table as the code bounds it; the analysis would take the range it can
// prove for the index, which can be wrong (USER 1:03A5: odd offsets of an even index, garbage
// words read as places, half a segment followed).
struct JumpOverride { uint64_t site; std::vector<uint64_t> targets; };

// Imports live at made-up addresses outside the image: an import slot reads as the address of
// "its" function, so a call through the slot resolves to a named function with a real prototype.
// (no round number: a program's own exception codes are 0xE0000001 and on, and PrintC::push_integer takes a number here for an import)
const uint64_t kExternBase = 0xE3A50000u;
// The software interrupts' made-up functions: vector n at F000:n*16 (languages/x86-16.cspec).
// What one hands back besides AX is named int_<register> (core/cpp/database.cc, buildDefaultName).
const uint64_t kInterruptBase = 0xF0000000u;

class Image : public LoadImage {
  std::shared_ptr<const std::vector<Span>> spans_;  // (read only: shared by every thread's analysis)
  std::map<uint64_t, uint64_t> slot_value_;        // import slot VA -> made-up function address
  std::string arch_;
  bool big_ = false;
  int slot_size_ = 4;
  uint64_t last_code_ = 0;                         // where the last instruction was read (loadFill)
 public:
  Image(const std::string& arch, std::shared_ptr<const std::vector<Span>> spans)
      : LoadImage("codebreaker"), spans_(std::move(spans)), arch_(arch) {
    big_ = arch.find(":BE:") != std::string::npos;
  }
  void setSlot(uint64_t slot_va, uint64_t value) { slot_value_[slot_va] = value; }
  const std::map<uint64_t, uint64_t>& slots() const { return slot_value_; }
  int slotSize() const { return slot_size_; }
  bool holds(uint64_t va) const {
    for (const auto& s : *spans_)
      if (va >= s.va && va - s.va < s.data.size()) return true;
    return false;
  }
  bool spans(uintb va) const override {
    uint64_t first = ~(uint64_t)0, end = 0;
    for (const auto& s : *spans_) {
      if (s.data.empty()) continue;
      first = std::min<uint64_t>(first, s.va);
      end = std::max<uint64_t>(end, s.va + s.data.size());
    }
    return va >= first && va < end;
  }
  bool isNowhere(uintb va) const override {
    if (arch_.rfind("x86:LE:16", 0) != 0 || holds(va)) return false;
    auto slot = slot_value_.upper_bound(va);
    return slot == slot_value_.begin() || va - (--slot)->first >= (uint64_t)slot_size_;
  }
  uintb zerosFrom(uintb va) const override {
    const bool x64 = arch_.rfind("x86:LE:64", 0) == 0;
    if (!x64 && arch_.rfind("x86:LE:32", 0) != 0) return 0;   // (16-bit code goes round within its segment)
    uint64_t end = x64 ? ~(uint64_t)0 : (uint64_t)1 << 32;
    if (va >= end) return 0;
    for (const auto& s : *spans_) {
      if (va >= s.va && va - s.va < s.data.size()) return 0;
      if (s.va > va && !s.data.empty()) end = std::min<uint64_t>(end, s.va);
    }
    auto slot = slot_value_.lower_bound(va);
    if (slot != slot_value_.end()) end = std::min<uint64_t>(end, slot->first);
    if (slot != slot_value_.begin() && va - (--slot)->first < (uint64_t)slot_size_) return 0;
    return end - va;
  }
  // The last instruction was read where the program has no bytes (they read as zeros).
  bool ranOut() const { return !holds(last_code_); }
  void loadFill(uint1* ptr, int4 size, const Address& addr) override {
    uint64_t a = addr.getOffset();
    if (size == 16) last_code_ = a;                // (the instruction reader's own size: sleigh.cc, resolve)
    for (int4 i = 0; i < size; ++i) {
      uint64_t va = a + (uint64_t)i;
      auto it = slot_value_.upper_bound(va);
      if (it != slot_value_.begin()) {
        --it;
        uint64_t k = va - it->first;
        if (k < (uint64_t)slot_size_) {
          int shift = 8 * (int)(big_ ? (slot_size_ - 1 - k) : k);
          ptr[i] = (uint1)(it->second >> shift);
          continue;
        }
      }
      ptr[i] = 0;
      for (const auto& s : *spans_)
        if (va >= s.va && va - s.va < s.data.size()) { ptr[i] = s.data[(size_t)(va - s.va)]; break; }
    }
  }
  string getArchType(void) const override { return arch_; }
  void adjustVma(long) override {}
};

// Control Flow Guard: the compiler writes an indirect call as `mov rax, <target>; call [<dispatch slot>]`, and the slot holds a
// stub that checks RAX and jumps to it. Read as written, the call goes to the stub with the target lost (Sea of Thieves'
// launcher: 1999 functions called "the slot" with RAX unset, and the C built from them called nothing). As the decompiler sees
// the code, a call or jump through the dispatch slot is a call or jump through RAX (`call rax` / `jmp rax`, the rest of the
// instruction NOPs), and a call of the check slot (it checks ECX/RCX and returns, changing nothing the caller keeps) is NOPs.
void unguardCalls(std::vector<Span>& spans, bool x64, uint64_t check, uint64_t dispatch) {
  for (Span& s : spans) {
    std::vector<uint8_t>& b = s.data;
    for (size_t i = 0; i + 6 <= b.size(); ++i) {
      if (b[i] != 0xFF || (b[i + 1] != 0x15 && b[i + 1] != 0x25)) continue;
      const bool call = b[i + 1] == 0x15;
      const uint32_t disp = (uint32_t)b[i + 2] | (uint32_t)b[i + 3] << 8 | (uint32_t)b[i + 4] << 16 | (uint32_t)b[i + 5] << 24;
      const uint64_t slot = x64 ? s.va + i + 6 + (uint64_t)(int64_t)(int32_t)disp : (uint64_t)disp;
      const bool rex = x64 && i > 0 && b[i - 1] == 0x48;   // (`rex.w jmp [rip+d]`, a tail call: the REX byte stays)
      if (slot == dispatch && dispatch != 0) {
        b[i + 1] = call ? 0xD0 : 0xE0;
        for (size_t k = 2; k < 6; ++k) b[i + k] = 0x90;
        i += 5;
      } else if (slot == check && check != 0 && call && !rex) {
        for (size_t k = 0; k < 6; ++k) b[i + k] = 0x90;
        i += 5;
      }
    }
  }
}

class Machine : public SleighArchitecture {
  Image* image_;
  // Its own instruction reader. The core shares one per language and thread, and a second program of the same processor took it from
  // the first: harmless in a program that opens one description, wrong in the kernel, which keeps many open.
  std::unique_ptr<Sleigh> reader_;
  Translate* buildTranslator(DocumentStorage&) override {
    reader_.reset(new Sleigh(loader, context));
    return reader_.get();
  }
  void buildLoader(DocumentStorage&) override {
    collectSpecFiles(*errorstream);
    loader = image_;
  }
  void resolveArchitecture(void) override {
    archid = getTarget();
    SleighArchitecture::resolveArchitecture();
    // (its compilers turn no comparison round that a number which is none decides, and say where one may be: with the flags of `ucomisd`)
    if (archid.find("x86:LE:64") != string::npos) {
      float_order_exact = true;
      nan_ignore_compare = false;
    }
  }
 public:
  Machine(const string& fname, const string& target, ostream* estream, Image* image)
      : SleighArchitecture(fname, target, estream), image_(image) {}
  const Image& image() const { return *image_; }
};

// x86, 32-bit: a function that returns with `ret N` (N > 0) removes its own N/4 arguments
// (stdcall); with a plain `ret` the caller cleans up (cdecl) and the argument count is left to
// the analysis.
//
// `self`: the function takes its first argument in ECX (a C++ member function's object) and
// removes the rest itself -- said by the describer, which saw ECX read before it is written.
//
// `float_result` 4 or 8: it returns a float or a double on the x87 stack (ST0) -- its callers read
// ST0 after the call, and as a four-byte EAX result every such read was an `extraout_ST0` nobody
// set. (Ten bytes would not fit the model's output: it became a hidden pointer to the result.)
// `wide`: it returns eight bytes that are no float, in EDX and EAX.
//
// The C library's checks for the first Pentiums' division (_adj_fdiv_m64, _adj_fpatan) work on the coprocessor's stack and give EAX, ECX and EDX back as they were:
// QUARTZ's 7D0D773C stores through the EDX it had before the call. `keeps_eax`: the describer saw that a function gives EAX back so (KERNEL32's BFF7426D).
void applyX86Proto(Machine& m, Funcdata* fd, const std::string& name, int pop, bool self = false,
                   bool second = false, int float_result = 0, const std::vector<std::string>& regs = {}, int stack = -1, bool wide = false, bool keeps_eax = false) {
  if (pop < 0) return;
  bool keeps = keeps_eax;
  for (const char* const division : {"_adj_fdiv_m", "_adj_fdivr_m", "_adj_fpatan", "_adj_fprem", "_adj_fptan"}) keeps = keeps || name.rfind(division, 0) == 0;
  const char* const keeper = keeps_eax ? "__keepseax" : "__keepsall";
  keeps = keeps && m.hasModel(keeper);
  if (keeps) m.getModel(keeper)->setPrintInDecl(false);   // (no compiler knows the name)
  FuncProto& fp = fd->getFuncProto();
  PrototypePieces pieces;
  // (`second`: and its second in EDX -- the two-register convention)
  pieces.model = m.getModel(keeps ? keeper : second ? "__fastcall" : self ? "__thiscall" : pop == 0 ? "__cdecl" : "__stdcall");
  pieces.name = name;
  // Every x86 function leaves a value in EAX and callers are free to use it; declaring the
  // result keeps it. Left to itself the analysis calls a function `void` whenever it does not
  // see the value used, and the function then returns nothing.
  pieces.outtype = keeps ? m.types->getTypeVoid()
                         : float_result == 4 || float_result == 8 ? m.types->getBase(float_result, TYPE_FLOAT)
                                                                  : m.types->getBase(wide ? 8 : 4, TYPE_INT);
  pieces.firstVarArgSlot = -1;
  if (self) {
    pieces.intypes.push_back(m.types->getBase(4, TYPE_INT));
    pieces.innames.push_back("self");
  }
  if (second) {
    pieces.intypes.push_back(m.types->getBase(4, TYPE_INT));
    pieces.innames.push_back("second");
  }
  for (int i = 0; i < pop / 4; ++i) {
    pieces.intypes.push_back(m.types->getBase(4, TYPE_INT));
    pieces.innames.push_back("a" + std::to_string(i + 1));
  }
  fp.setPieces(pieces);
  if (!regs.empty()) {
    // a function compiled to take arguments in registers no model names (Visual C++'s whole-program code: its object in EDI, a
    // count in EAX): those registers, then its stack arguments -- `ret N`'s, or as many as its code reads -- in their slots
    std::vector<ParameterPieces> in;
    std::vector<std::string> names;
    for (const std::string& r : regs) {
      std::string upper = r;
      for (char& ch : upper) ch = (char)std::toupper((unsigned char)ch);
      const VarnodeData& vd = m.translate->getRegister(upper);
      ParameterPieces p;
      p.addr = Address(vd.space, vd.offset);
      p.type = m.types->getBase(4, TYPE_INT);
      p.flags = 0;
      in.push_back(p);
      names.push_back("in_" + r);
    }
    const int words = pop > 0 ? pop / 4 : std::max(stack, 0);
    for (int i = 0; i < words; ++i) {
      ParameterPieces p;
      p.addr = Address(m.getStackSpace(), (uintb)(4 + 4 * i));
      p.type = m.types->getBase(4, TYPE_INT);
      p.flags = 0;
      in.push_back(p);
      names.push_back("a" + std::to_string(i + 1));
    }
    fp.setCustomInputs(in, names);
    fp.setExtraPop(4 + pop);
    fp.setInputLock(true);
    fp.setModelLock(true);
    fp.setOutputLock(true);
    return;
  }
  // The stdcall model says only "the callee removes some bytes"; left at that, the analysis has
  // to solve for how many, and when it solves wrong every stack reference after the call is off
  // by four. We know the number: the return address plus the function's own `ret N`.
  fp.setExtraPop(4 + pop);
  // With `ret N` the argument count is known; with a plain `ret` it is left to the analysis.
  // The argument TYPES are placeholders either way (four bytes each).
  fp.setInputLock(pop > 0 || self);
  fp.setModelLock(true);
  fp.setOutputLock(true);
}

// The <type> grammar above; `names` collects the structure names it uses (checked against the
// `T` lines once the whole description is read).
bool typeSpecOk(const std::string& t, std::set<std::string>* names) {
  if (t.empty()) return false;
  if (t[0] == '*') return typeSpecOk(t.substr(1), names);
  if (t[0] == '[') {
    size_t e = t.find(']');
    if (e == std::string::npos || e == 1) return false;
    for (size_t i = 1; i < e; ++i) if (!std::isdigit((unsigned char)t[i])) return false;
    if (std::atoi(t.substr(1, e - 1).c_str()) <= 0) return false;
    return typeSpecOk(t.substr(e + 1), names);
  }
  if (std::isdigit((unsigned char)t[0])) {
    size_t i = 0;
    while (i < t.size() && std::isdigit((unsigned char)t[i])) ++i;
    int size = std::atoi(t.substr(0, i).c_str());
    if (size <= 0 || size > 16) return false;
    if (i == t.size()) return true;
    return i + 1 == t.size() && std::string("iupxf").find(t[i]) != std::string::npos;
  }
  if (!(std::isalpha((unsigned char)t[0]) || t[0] == '_')) return false;
  for (char c : t) if (!(std::isalnum((unsigned char)c) || c == '_')) return false;
  if (names) names->insert(t);
  return true;
}

// `<type>[:name]` (see ProtoType). False when the token is not one.
bool parseProtoType(const std::string& tok, ProtoType& t, std::set<std::string>* names = nullptr) {
  size_t c = tok.find(':');
  t.spec = tok.substr(0, c);
  t.name = c == std::string::npos ? std::string() : tok.substr(c + 1);
  return typeSpecOk(t.spec, names);
}

bool parseProto(const std::vector<std::string>& f, Proto& p, std::string& why, std::set<std::string>* names) {
  const std::string& r = f[2];
  if (r == "void") { p.resultKnown = p.resultVoid = true; }
  else if (r != "-") {
    if (!parseProtoType(r, p.result, names)) { why = "result `" + r + "`"; return false; }
    p.resultKnown = true;
  }
  const std::string& a = f[3];
  if (a == "void") p.argsKnown = true;
  else if (a != "-") {
    p.argsKnown = true;
    std::stringstream as(a);
    std::string t;
    while (std::getline(as, t, ',')) {
      if (t == "...") { p.varargs = true; continue; }
      if (p.varargs) { why = "`...` before the last argument"; return false; }
      ProtoType pt;
      if (!parseProtoType(t, pt, names)) { why = "argument `" + t + "`"; return false; }
      p.args.push_back(pt);
    }
  }
  for (size_t i = 4; i < f.size(); ++i) {
    if (f[i] == "noreturn") p.noreturn = true;
    else if (!f[i].empty()) { why = "flag `" + f[i] + "`"; return false; }
  }
  return true;
}

// A <type> as the machine's data-type (structures by the names their `T` lines gave them, made
// in setUp before anything uses them).
Datatype* resolveType(Machine& m, const std::string& t) {
  if (t[0] == '*') {
    Datatype* to = resolveType(m, t.substr(1));
    return m.types->getTypePointer(m.types->getSizeOfPointer(), to, m.getDefaultDataSpace()->getWordSize());
  }
  if (t[0] == '[') {
    size_t e = t.find(']');
    Datatype* el = resolveType(m, t.substr(e + 1));
    return m.types->getTypeArray(std::atoi(t.substr(1, e - 1).c_str()), el);
  }
  if (std::isdigit((unsigned char)t[0])) {
    size_t i = 0;
    while (i < t.size() && std::isdigit((unsigned char)t[i])) ++i;
    int size = std::atoi(t.substr(0, i).c_str());
    switch (i < t.size() ? t[i] : 'i') {
      case 'u': return m.types->getBase(size, TYPE_UINT);
      case 'x': return m.types->getBase(size, TYPE_UNKNOWN);
      case 'f': return m.types->getBase(size, TYPE_FLOAT);
      case 'p': return m.types->getTypePointer(size, m.types->getBase(1, TYPE_UNKNOWN),
                                                m.getDefaultDataSpace()->getWordSize());
      default:  return m.types->getBase(size, TYPE_INT);
    }
  }
  return m.types->findByName(t);
}
Datatype* protoDatatype(Machine& m, const ProtoType& t) { return resolveType(m, t.spec); }

// PowerPC, more than eight integer arguments: the homed cspec describes no stack arguments (see
// its header: a general "the stack above sp+8 is arguments" made locals read as outgoing
// arguments), so the model cannot place a ninth. A stated prototype says exactly how many there
// are, so each is placed by hand: r3..r10, then the caller's 8-byte slots from sp+0x50 (the
// Xbox 360 compilers' layout: every caller of NtCreateFile stores its ninth at sp+0x54), a value
// smaller than its register or slot in the low-order (big-endian: last) bytes. Only integers and
// pointers -- with a float argument the prototype is left as the model could make it.
void placeStackArguments(Machine& m, FuncProto& fp, const Proto& p, const PrototypePieces& pieces) {
  if (!m.translate->isBigEndian()) return;
  const VarnodeData* r3 = nullptr;
  try { r3 = &m.translate->getRegister("r3"); } catch (LowlevelError&) { return; }
  auto plain = [](Datatype* t) {                   // (an integer or pointer that fits a register)
    type_metatype mt = t->getMetatype();
    return t->getSize() <= 8 && mt != TYPE_FLOAT && mt != TYPE_STRUCT && mt != TYPE_ARRAY && mt != TYPE_UNION;
  };
  for (Datatype* t : pieces.intypes)
    if (!plain(t)) return;
  if (pieces.outtype->getMetatype() != TYPE_VOID && !plain(pieces.outtype)) return;
  AddrSpace* stack = m.getStackSpace();
  if (stack == nullptr) return;
  fp.clearInput();
  ParameterPieces out;
  out.type = pieces.outtype;
  out.flags = 0;
  if (out.type->getMetatype() == TYPE_VOID) out.addr = Address();
  else out.addr = Address(r3->space, r3->offset + (8 - out.type->getSize()));
  fp.setOutput(out);
  for (size_t i = 0; i < p.args.size(); ++i) {
    ParameterPieces in;
    in.type = pieces.intypes[i];
    in.flags = ParameterPieces::typelock | ParameterPieces::namelock;
    const int sz = in.type->getSize();
    if (i < 8) {
      const VarnodeData& r = m.translate->getRegister("r" + std::to_string(3 + i));
      in.addr = Address(r.space, r.offset + (8 - sz));
    } else {
      in.addr = Address(stack, 0x50 + 8 * (i - 8) + (8 - sz));
    }
    fp.setParam((int4)i, pieces.innames[i], in);
  }
  fp.setInputErrors(false);
}

// The `T` structures, as the machine's data-types: all named first (a field may point to one
// defined later, or to its own structure), then laid out -- a structure held by value in another
// laid out before it. A layout that does not fit (a field past the end, two fields overlapping)
// is an error in the description.
void buildStructs(Machine& m, const std::vector<StructDef>& defs) {
  std::map<std::string, size_t> index;
  for (size_t i = 0; i < defs.size(); ++i) {
    index[defs[i].name] = i;
    m.types->getTypeStruct(defs[i].name);
  }
  std::vector<int> state(defs.size(), 0);         // 0 not laid out, 1 being laid out, 2 done
  std::function<void(size_t)> layOut = [&](size_t i) {
    if (state[i] == 2) return;
    if (state[i] == 1) throw LowlevelError("structure " + defs[i].name + " holds itself by value");
    state[i] = 1;
    std::vector<TypeField> fields;
    int4 id = 0;
    for (const auto& f : defs[i].fields) {
      std::string base = f.spec;                   // (what it holds by value: past any [N])
      while (!base.empty() && base[0] == '[') base = base.substr(base.find(']') + 1);
      if (!base.empty() && base[0] != '*') {
        auto dep = index.find(base);
        if (dep != index.end()) layOut(dep->second);
      }
      Datatype* t = resolveType(m, f.spec);
      if (t == nullptr) throw LowlevelError("structure " + defs[i].name + ": unknown type " + f.spec);
      fields.emplace_back(id++, (int4)f.offset, f.name, t);
    }
    std::sort(fields.begin(), fields.end(), [](const TypeField& a, const TypeField& b) { return a.offset < b.offset; });
    m.types->assignFixedFields((TypeStruct*)m.types->findByName(defs[i].name), fields, (int4)defs[i].size);
    state[i] = 2;
  };
  for (size_t i = 0; i < defs.size(); ++i) layOut(i);
}

// A System V function whose result is two words (RAX and RDX): that much is known of it; its arguments are the analysis's to find.
constexpr const char* kTwoWords = "two_words";
void applyTwoWords(Machine& m, FuncProto& fp, const std::string& name) {
  PrototypePieces pieces;
  pieces.model = m.getModel("__sysvpair");
  pieces.name = name;
  pieces.outtype = m.types->findByName(kTwoWords);
  pieces.firstVarArgSlot = -1;
  fp.setPieces(pieces);
  fp.setInputLock(false);
  fp.setOutputLock(true);
  fp.setModelLock(true);
}

// The describer's prototype over whatever the model gave: the arguments and the result it
// states are locked (each caller passes exactly those, the body reads them as those types); what
// it leaves as `-` stays the analysis's. noreturn: a call to it ends the caller's path there --
// without it the analysis follows `bl KeBugCheckEx` into the padding after it, or into the next
// function.
void applyProto(Machine& m, Funcdata* fd, const std::string& name, const Proto& p) {
  FuncProto& fp = fd->getFuncProto();
  if (p.argsKnown || p.resultKnown) {
    PrototypePieces pieces;
    pieces.model = m.getModel(fp.getModelName());
    pieces.name = name;
    // (an unstated result: a placeholder, unlocked -- the analysis decides it as before)
    pieces.outtype = (!p.resultKnown || p.resultVoid) ? m.types->getTypeVoid() : protoDatatype(m, p.result);
    pieces.firstVarArgSlot = p.varargs ? (int)p.args.size() : -1;
    for (size_t i = 0; i < p.args.size(); ++i) {
      pieces.intypes.push_back(protoDatatype(m, p.args[i]));
      pieces.innames.push_back(p.args[i].name.empty() ? "a" + std::to_string(i + 1) : p.args[i].name);
    }
    fp.setPieces(pieces);
    if (fp.hasInputErrors()) placeStackArguments(m, fp, p, pieces);
    fp.setInputLock(p.argsKnown);
    fp.setOutputLock(p.resultKnown);
    fp.setModelLock(true);
  }
  if (p.noreturn) fp.setNoReturn(true);
}

bool readFile(const std::string& path, uint64_t off, uint64_t size, std::vector<uint8_t>& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  in.seekg((std::streamoff)off);
  out.resize((size_t)size);
  in.read((char*)out.data(), (std::streamsize)size);
  out.resize((size_t)in.gcount());
  return true;
}

std::vector<std::string> split(const std::string& line) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : line) {
    if (c == '\t') { out.push_back(cur); cur.clear(); }
    else if (c != '\r') cur += c;
  }
  out.push_back(cur);
  return out;
}

// What the description says, read once; every analysis (one per thread) is built from it
struct Description {
  std::string path, arch;
  bool codeOrder = false;                          // (`codeorder`: the bodies of an `if` in the order of their code, as the source had them)
  std::vector<Fact> funcs, imports, externs;
  std::vector<std::pair<std::string, uint64_t>> regs;
  struct RegAt { uint64_t va; std::string reg; uint64_t value; };
  std::map<uint64_t, std::vector<std::pair<std::string, int>>> argumentsRead;   // function -> what it reads as its caller left it: a register, or `s28` (the stack at its entry), and the bytes
  std::map<uint64_t, std::vector<std::string>> argumentsNone;   // function -> the registers it does not read as its caller left them
  std::map<uintb, uint4> tableLengths;             // how many entries the table of a switch jump has (`table <site> <entries>`), where the jump checks no bound
  std::vector<uint64_t> resultsRead;               // functions whose callers read a result in EAX (`resultread <va>`): given back, whatever else its value is used for
  std::map<uint64_t, int> floatResults;            // functions whose result is a number in XMM0 (`floatresult <va> 8`), and its bytes
  std::vector<uint64_t> noResults;                 // functions that give nothing back (`noresult <va>`): `void`, whatever EAX holds as they return
  std::vector<RegAt> regsAt;                       // what a register holds on entry to one function (`regat <va> <register> <value>`)
  // `regtype <register> <type> <name>`: what a register holds on entry to every function, typed and
  // named (PowerPC kernel code: r13 is the processor's KPCR, never written)
  struct RegType { std::string reg, spec, name; };
  std::vector<RegType> regtypes;
  std::shared_ptr<const std::vector<Span>> spans;
  std::vector<CallSite> calls;
  std::vector<JumpOverride> jumps;
  std::vector<uint64_t> retjumps;                  // returns that are jumps (`R <address>`)
  std::map<uint64_t, Proto> protos;                // `P` lines, by function address
  std::vector<StructDef> structs;                  // `T` lines
  std::vector<GlobalDef> globals;                  // `G` lines
  std::set<std::string> typeNames;                 // structures the types above name
  std::set<uint64_t> only;
  bool x86_32 = false;
  bool flat = false;                               // (one address space: every processor but 16-bit x86)
};

// One analysis: a Machine over the description, every function, import and interrupt registered,
// and the functions to write, in the description's order. Its analysis state is its own, so
// several can run at once, one per thread.
struct Analysis {
  std::ostringstream errs;
  DocumentStorage store;
  Image* image = nullptr;                          // (the machine owns it)
  std::unique_ptr<Machine> m;
  std::vector<std::pair<Funcdata*, Fact>> todo;
  std::set<const Symbol*> registered;              // the global symbols the description made
};

void setUp(Analysis& a, const Description& d) {
  const std::vector<Fact>& imports = d.imports;
  const bool x86_32 = d.x86_32;
  a.image = new Image(d.arch, d.spans);
  for (size_t i = 0; i < imports.size(); ++i)
    a.image->setSlot(imports[i].va, kExternBase + (uint64_t)i * PrintC::importStride);
  a.m.reset(new Machine(d.path, d.arch, &a.errs, a.image));
  Machine& m = *a.m;
  m.jumptable_lengths = d.tableLengths;
  m.init(a.store);
  m.readonlypropagate = true;
  // Nothing stops an escaped local's aliasing: a buffer whose address is passed on is as long as
  // the callee writes, not as the array the analysis guessed (KRNL386 fills a struct and reads
  // a field past what it sized as the array -- read as a variable never set)
  m.alias_block_level = 0;
  m.max_instructions = g_max_instructions;       // a wrong function start must fail quickly, not walk memory
  AddrSpace* code = m.getDefaultCodeSpace();
  Scope* glb = m.symboltab->getGlobalScope();
  // An import slot never changes while the module runs: reading one gives a constant, so a
  // call through it -- directly or after the slot was copied to a register -- is a call to
  // that import.
  for (const auto& kv : a.image->slots())
    m.symboltab->setPropertyRange(Varnode::readonly, Range(code, kv.first, kv.first + a.image->slotSize() - 1));

  for (size_t i = 0; i < imports.size(); ++i) {
    Address ea(code, (uintb)kExternBase + (uintb)i * PrintC::importStride);
    Funcdata* fd = glb->addFunction(ea, imports[i].name)->getFunction();
    if (x86_32) applyX86Proto(m, fd, imports[i].name, imports[i].pop, imports[i].model == "__thiscall" || imports[i].model == "__fastcall", imports[i].model == "__fastcall");
    // A prototype the describer states for the import, keyed by its slot (x64: the header's declaration, since no `ret N`
    // counts the arguments)
    auto p = d.protos.find(imports[i].va);
    if (p != d.protos.end()) applyProto(m, fd, imports[i].name, p->second);
  }
  for (const auto& r : d.regs) {                   // a register known to hold one value throughout
    const VarnodeData& vd = m.translate->getRegister(r.first);
    TrackedSet& ts = m.context->getTrackedDefault();
    ts.emplace_back();
    ts.back().loc = vd;
    ts.back().val = (uintb)r.second;
    if (r.first == "DS") {                         // (the data segment: a constant segment that is
      PrintC::dataSegmentKnown = true;             // another one is printed whole -- PrintC::nearSegment)
      PrintC::dataSegment = (uintb)r.second;
    }
  }
  for (const Description::RegAt& r : d.regsAt) {   // (at a function's entry only: what holds there already -- the direction flag is clear -- and this one)
    const Address at(m.getDefaultCodeSpace(), r.va);
    TrackedSet set = m.context->getTrackedSet(at);
    set.emplace_back();
    set.back().loc = m.translate->getRegister(r.reg);
    set.back().val = (uintb)r.value;
    m.context->createSet(at, at + 1) = set;
  }
  if (m.hasModel("__sysvpair")) {   // (64-bit x86 in the System V convention: a result of two words is a structure of them)
    std::vector<StructDef> pair(1);
    pair[0].name = kTwoWords;
    pair[0].size = 16;
    pair[0].fields = {{0, "8x", "low"}, {8, "8x", "high"}};
    buildStructs(m, pair);
    for (const char* nm : {"__sysv", "__sysvpair"}) m.getModel(nm)->setPrintInDecl(false);
  }
  auto applyModel = [&](Funcdata* fd, const Fact& f) {
    if (f.model == "inline") { fd->getFuncProto().setInline(true); return; }
    if (f.model == "__sysvpair" && m.hasModel(f.model)) { applyTwoWords(m, fd->getFuncProto(), f.name); return; }
    if (x86_32 && f.model.rfind("__regs:", 0) == 0) {   // (`__regs:eax,edi` -- and its stack words, `/2`, when its callers clean up)
      std::string list = f.model.substr(7);
      int stack = -1;
      if (const size_t slash = list.find('/'); slash != std::string::npos) { stack = atoi(list.c_str() + slash + 1); list.resize(slash); }
      std::vector<std::string> regs;
      std::stringstream rs(list);
      for (std::string r; std::getline(rs, r, ',');) if (!r.empty()) regs.push_back(r);
      applyX86Proto(m, fd, f.name, f.pop, false, false, f.result_float ? f.result : 0, regs, stack, !f.result_float && f.result == 8);
      return;
    }
    if (x86_32) { applyX86Proto(m, fd, f.name, f.pop, f.model == "__thiscall" || f.model == "__fastcall",
                                f.model == "__fastcall", f.result_float ? f.result : 0, {}, -1, !f.result_float && f.result == 8, f.model == "__keepseax"); return; }
    if (f.model.rfind("__lshift16", 0) == 0 && m.hasModel(f.model)) {
      // a C runtime long shift: (long in DX:AX, count in CL) -> long in DX:AX, and nothing else
      PrototypePieces pieces;
      pieces.model = m.getModel(f.model);
      pieces.name = f.name;
      pieces.outtype = m.types->getBase(4, TYPE_INT);
      pieces.firstVarArgSlot = -1;
      pieces.intypes = {m.types->getBase(4, TYPE_INT), m.types->getBase(1, TYPE_UINT)};
      pieces.innames = {"value", "count"};
      FuncProto& fp = fd->getFuncProto();
      fp.setPieces(pieces);
      fp.setInputLock(true);
      fp.setOutputLock(true);
      return;
    }
    if (!f.model.empty() && m.hasModel(f.model)) {
      FuncProto& fp = fd->getFuncProto();
      const int ret_addr = f.model.find("far") != std::string::npos ? 4 : 2;
      if (f.pop >= 0 && !f.args.empty() && f.model.find("fastcall") != std::string::npos) {
        // Microsoft's _fastcall, its arguments where the description says: some of AX, DX and BX (`ax,bx,4p,2`), then the sizes of those on the
        // stack from the return address up. The model has the registers filled in order, whichever the function reads.
        PrototypePieces pieces;
        pieces.model = m.getModel(f.model);
        pieces.name = f.name;
        pieces.outtype = m.types->getBase(f.result == 4 || f.result == 1 ? f.result : 2, TYPE_INT);
        pieces.firstVarArgSlot = -1;
        std::vector<ParameterPieces> in;
        std::vector<std::string> names;
        int at = ret_addr;
        for (size_t i = 0; i < f.args.size(); ++i) {
          const std::string& a = f.args[i];
          ParameterPieces p;
          p.flags = 0;
          if (std::isalpha((unsigned char)a[0])) {
            std::string upper = a;
            for (char& ch : upper) ch = (char)std::toupper((unsigned char)ch);
            const VarnodeData& vd = m.translate->getRegister(upper);
            p.addr = Address(vd.space, vd.offset);
            p.type = m.types->getBase(2, TYPE_INT);
          } else {
            const int size = atoi(a.c_str());
            p.addr = Address(m.getStackSpace(), (uintb)at);
            p.type = a.back() == 'p' ? m.types->getTypePointer(size, m.types->getBase(1, TYPE_UNKNOWN), m.getDefaultDataSpace()->getWordSize())
                                     : m.types->getBase(size, TYPE_INT);
            at += size;
          }
          pieces.intypes.push_back(p.type);
          names.push_back("a" + std::to_string(i + 1));
          in.push_back(p);
        }
        pieces.innames = names;
        fp.setPieces(pieces);
        fp.setCustomInputs(in, names);
        fp.setInputLock(true);
        fp.setOutputLock(f.result == 1 || f.result == 2 || f.result == 4);
        fp.setModelLock(true);
        fp.setExtraPop(f.pop + ret_addr);
        return;
      }
      // (and a function the caller cleans up after, with its arguments' sizes given: those --
      // left to the analysis, each caller guessed for itself, SETUPX 24:0F1E's size lost)
      std::vector<std::string> sizes(f.pop > 0 ? f.pop / 2 : 0, "2");
      if (f.pop == 0) sizes = f.args;
      if ((f.pop > 0 && f.model.find("stdcall") != std::string::npos) ||
          (f.pop == 0 && !f.args.empty() && f.model.find("cdecl") != std::string::npos)) {
        // 16-bit, the function removes its own arguments: `ret N` / `retf N` states how many
        // bytes there are, so the arguments are N/2 words. (Their types are placeholders; a
        // far pointer is two of them.) Without this the analysis decides per function how
        // many it sees used, and a function that ignores an argument is rebuilt removing
        // fewer bytes than its callers pushed.
        PrototypePieces pieces;
        pieces.model = m.getModel(f.model);
        pieces.name = f.name;
        pieces.outtype = m.types->getBase(2, TYPE_INT);
        pieces.firstVarArgSlot = -1;
        for (size_t i = 0; i < sizes.size(); ++i) {
          // (`...` last: its callers pass different numbers of words past these -- each call passes what it pushes)
          if (sizes[i] == "...") { pieces.firstVarArgSlot = (int)i; break; }
          if (sizes[i] == "0") continue;   // (`0`: it takes no arguments, and the words on the stack at its calls are another call's)
          // (`4p`: a far pointer -- as a 4-byte number it was dereferenced as a near one)
          if (sizes[i] == "4p")
            pieces.intypes.push_back(m.types->getTypePointer(4, m.types->getBase(1, TYPE_UNKNOWN),
                                                             m.getDefaultDataSpace()->getWordSize()));
          else
            pieces.intypes.push_back(m.types->getBase(atoi(sizes[i].c_str()), TYPE_INT));
          pieces.innames.push_back("a" + std::to_string(i + 1));
        }
        if (f.result == 1 || f.result == 2 || f.result == 4)
          pieces.outtype = m.types->getBase(f.result, answersInFlag(f.model) ? TYPE_BOOL : TYPE_INT);
        fp.setPieces(pieces);
        fp.setInputLock(true);
        // the result: what its instructions leave in AX (DX:AX) when it returns, where the
        // description says (an export's caller is Windows: nothing in the module shows it read);
        // otherwise two bytes or four, left to the analysis
        fp.setOutputLock(f.result == 1 || f.result == 2 || f.result == 4);
      } else {
        fp.setModel(m.getModel(f.model));
        if (f.result == 1 || f.result == 2 || f.result == 4) {
          // the arguments left to the analysis, the result as the description says
          PrototypePieces pieces;
          pieces.model = m.getModel(f.model);
          pieces.name = f.name;
          pieces.outtype = m.types->getBase(f.result, answersInFlag(f.model) ? TYPE_BOOL : TYPE_INT);
          pieces.firstVarArgSlot = -1;
          fp.setPieces(pieces);
          fp.setInputLock(false);
          fp.setOutputLock(true);
        }
      }
      fp.setModelLock(true);
      // the bytes a function removes: its own `ret N` plus the return address
      if (f.pop >= 0) fp.setExtraPop(f.pop + ret_addr);
    }
  };
  buildStructs(m, d.structs);
  for (const auto& g : d.globals) {               // (named and typed: the analysis keeps them)
    Datatype* t = resolveType(m, g.spec);
    if (t == nullptr) throw LowlevelError("global " + g.name + ": unknown type " + g.spec);
    AddrSpace* where = m.getDefaultDataSpace();
    if (!g.space.empty()) {                       // (another of the processor's spaces, by its name in any case)
      where = nullptr;
      for (int4 i = 0; i < m.numSpaces() && where == nullptr; ++i) {
        AddrSpace* s = m.getSpace(i);
        if (s == nullptr || s->getName().size() != g.space.size()) continue;
        bool same = true;
        for (size_t k = 0; k < g.space.size(); ++k)
          same = same && std::tolower((unsigned char)s->getName()[k]) == std::tolower((unsigned char)g.space[k]);
        if (same) where = s;
      }
      if (where == nullptr) throw LowlevelError("global " + g.name + ": no address space " + g.space);
    }
    glb->addSymbol(g.name, t, Address(where, (uintb)g.va), Address());
  }
  for (const auto& x : d.externs) {
    Address ea(code, (uintb)x.va);
    Funcdata* fd = glb->addFunction(ea, x.name)->getFunction();
    applyModel(fd, x);
    auto p = d.protos.find(x.va);
    if (p != d.protos.end()) applyProto(m, fd, x.name, p->second);
  }
  // 16-bit: the software interrupts. The compiler spec turns `INT n` into a call to F000:n*16
  // (its swi fixup); each of those is a function int<n> taking its arguments and giving its
  // result in registers (__int16), so what the code puts in them before the interrupt is seen.
  if (!x86_32 && m.hasModel("__int16")) {
    for (const char* nm : {"__int16", "__int16keepds", "__int16keepseg", "__int16keepregs"})  // its registers are its arguments, by position
      if (m.hasModel(nm)) m.getModel(nm)->keepArgumentHoles();
    for (int v = 0; v < 256; ++v) {
      char nm[16];
      std::snprintf(nm, sizeof(nm), "int%02x", v);
      Fact x{kInterruptBase + (uint64_t)v * 16, nm, -1,
             (v == 0x21 || v == 0x2f || !m.hasModel("__int16keepds")) ? "__int16" : "__int16keepds"};
      Address ea(code, (uintb)x.va);
      applyModel(glb->addFunction(ea, x.name)->getFunction(), x);
    }
  }
  m.as_compiled = d.codeOrder;
  const std::set<uint64_t> read(d.resultsRead.begin(), d.resultsRead.end());
  const std::set<uint64_t> none(d.noResults.begin(), d.noResults.end());
  for (const auto& f : d.funcs) {
    Address addr(code, (uintb)f.va);
    Funcdata* fd = glb->addFunction(addr, f.name)->getFunction();
    if (read.count(f.va) != 0) fd->getFuncProto().setResultRead(true);
    if (const auto arguments = d.argumentsRead.find(f.va); arguments != d.argumentsRead.end()) {
      std::vector<VarnodeData> places;
      std::vector<int4> numbers;   // which argument each is
      for (const auto& [where, size] : arguments->second) {
        VarnodeData v;
        if (where[0] == 's') v.space = m.getStackSpace(), v.offset = (uintb)strtoull(where.c_str() + 1, nullptr, 16);
        else v = m.translate->getRegister(where);
        v.size = (uint4)size;
        places.push_back(v);
        const auto among = [&](std::initializer_list<const char*> names) { return std::any_of(names.begin(), names.end(), [&](const char* n) { return where == n; }); };
        if (f.model.rfind("__sysv", 0) == 0) {   // (the floating-point ones are counted for themselves, and written first)
          int floats = 0;
          for (const auto& [other, bytes] : arguments->second)
            if (other.compare(0, 3, "XMM") == 0) floats = std::max(floats, other[3] - '0' + 1);
          numbers.push_back(where[0] == 's' ? floats + 6 + (int4)((v.offset - 8) / 8)
                            : where.compare(0, 3, "XMM") == 0 ? where[3] - '0'
                            : floats + (among({"DIL", "DI", "EDI", "RDI"}) ? 0 : among({"SIL", "SI", "ESI", "RSI"}) ? 1 : among({"DL", "DX", "EDX", "RDX"}) ? 2
                                        : among({"CL", "CX", "ECX", "RCX"}) ? 3 : where.compare(0, 2, "R8") == 0 ? 4 : 5));
          continue;
        }
        numbers.push_back(where[0] == 's' ? (int4)((v.offset - 8) / 8)
                          : where.compare(0, 3, "XMM") == 0 ? where[3] - '0'
                          : among({"CL", "CX", "ECX", "RCX"}) ? 0 : among({"DL", "DX", "EDX", "RDX"}) ? 1 : where.compare(0, 2, "R8") == 0 ? 2 : 3);
      }
      fd->getFuncProto().setArgumentsRead(places, numbers);
    }
    if (const auto none = d.argumentsNone.find(f.va); none != d.argumentsNone.end()) {
      std::vector<VarnodeData> places;
      for (const std::string& where : none->second) places.push_back(m.translate->getRegister(where));
      fd->getFuncProto().setArgumentsNone(places);
    }
    applyModel(fd, f);
    auto p = d.protos.find(f.va);
    if (p != d.protos.end() && f.model != "inline") applyProto(m, fd, f.name, p->second);
    if (none.count(f.va) != 0 && f.model != "inline" && (p == d.protos.end() || !p->second.resultKnown)) {
      ParameterPieces nothing;
      nothing.type = m.types->getTypeVoid();
      nothing.flags = 0;
      fd->getFuncProto().setOutput(nothing);
      fd->getFuncProto().setOutputLock(true);
    }
    if (const auto size = d.floatResults.find(f.va); size != d.floatResults.end() && f.model != "inline" && (p == d.protos.end() || !p->second.resultKnown)) {
      const VarnodeData& r = m.translate->getRegister(size->second == 4 ? "XMM0_Da" : "XMM0_Qa");
      ParameterPieces number;
      number.addr = Address(r.space, r.offset);
      number.type = m.types->getBase(size->second, TYPE_FLOAT);
      number.flags = 0;
      fd->getFuncProto().setOutput(number);
      fd->getFuncProto().setOutputLock(true);
    }
    // a function the compiler's specification replaces calls of (x86win.cspec: _EH_prolog3 builds the
    // caller's frame, _SEH_epilog4 tears it down): every call of it is that fixup's p-code
    if (const int4 fixup = m.pcodeinjectlib->getCallFixupForTarget(f.name); fixup >= 0)
      fd->getFuncProto().setInjectId(fixup);
    if (f.model != "inline" && (d.only.empty() || d.only.count(f.va))) a.todo.push_back({fd, f});
  }
  // each register's value on entry, as a variable of every function's own (its local scope, over
  // the whole function: the analysis reads `pcr->current_irql`, not `*(in_r13 + 0x18)`). The value
  // sits in the register's low-order bytes when the type is smaller (big-endian: the last ones).
  for (const auto& rt : d.regtypes) {
    const VarnodeData& r = m.translate->getRegister(rt.reg);
    Datatype* t = resolveType(m, rt.spec);
    if (t == nullptr || t->getSize() > (int4)r.size) throw LowlevelError("regtype " + rt.reg + ": type " + rt.spec);
    Address ra(r.space, r.offset + (m.translate->isBigEndian() ? r.size - t->getSize() : 0));
    for (auto& td : a.todo) {
      ScopeLocal* loc = td.first->getScopeLocal();
      Symbol* sym = loc->addSymbol(rt.name, t, ra, Address())->getSymbol();
      loc->setAttribute(sym, Varnode::typelock | Varnode::namelock);
    }
  }
  for (MapIterator it = glb->begin(); it != glb->end(); ++it) a.registered.insert((*it)->getSymbol());
}

// Each function is decompiled from the description alone, not from what the functions before it
// left: the global variables (and functions called by address) an analysis names are its own,
// and go with it. Kept, the next function to touch the same global took over the type the
// earlier one had given it -- a function's C depended on which ran before it in the same process
// (`uRam10500071` alone, `xRam10500071` after another), and the per-function cache
// (codebreaker/decompile/decompiler.py) would have handed back either.
void forgetGlobals(Analysis& a) {
  Scope* glb = a.m->symboltab->getGlobalScope();
  std::set<Symbol*> made;
  for (MapIterator it = glb->begin(); it != glb->end(); ++it) {
    Symbol* sym = (*it)->getSymbol();
    if (!a.registered.count(sym)) made.insert(sym);
  }
  for (Symbol* sym : made) glb->removeSymbol(sym);
}

// ---- Structures (docs/design/decompiler.md, "Structures") ---------------------------------------
// CB_STRUCTS=1. The analysis types memory by what each single access reads, so a structure shows
// as pointer arithmetic: `*(int4 *)(p + 8)`, `*(int2 *)(p + 0x10)`. Here every load and store is
// a constraint on the variable it goes through: "points at something with a field of this size at
// this offset". The address is followed back through constant additions (`q = p + 8; *(q + 4)` is
// p's field at 12) and, in 16-bit code, through a near segment (the DS or SS the function was
// entered with) or a far pointer -- a four-byte variable whose high word is the segment and whose
// low word, plus constants, the offset (`les bx, p; mov ax, es:[bx+8]`). A variable's constraints are solved
// together: it is a structure when it has fields at two or more offsets, none overlapping, none
// negative, and it is never indexed by a value only known when the program runs (that is an
// array). Such a variable is given a structure with exactly those fields -- their offsets and
// sizes, the rest of the layout unknown and left as padding -- and the function is analysed again
// with it, so its C reads `p->f_8`. Each structure is the function's own, named after it and the
// variable, and reported before the function as
//   /*@S <name> <bytes> <offset>:<bytes>:<type> ... */
// (each type one word: see typeToken)
// The function's prototype is put back afterwards: what one function learned about its own
// parameters does not change how the next one sees its calls (each function from the description
// alone, as with the globals).
thread_local bool g_structs = false;

// ----------------------------------------------------------------------------------------------- L2
// PrintIR, first stage (docs/design/l2.md): with CB_L2=1, each
// function is preceded by `/*@L2 {...} */`, its type as L2 JSON -- the hub IR's "fn": convention,
// near or far, the bytes it removes, each parameter's type and where it is (stack offset or
// register), the result's type and where it is. Pointers carry their address space. Off by
// default: the C is not changed. The body follows (PrintL2, below); codebreaker.translate.l2.validate
// judges the document.
thread_local bool g_l2 = false;
thread_local bool g_frame16 = false;        // (CB_FRAME16: each L2 Local says where the original keeps it)

std::string jsonText(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if (c == '/' && !out.empty() && out.back() == '*') out += "\\/";   // (never `*/`: a note is a comment)
    else if ((unsigned char)c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
    else out += c;
  }
  return out + "\"";
}

// The four-byte pointers of 16-bit code that are 32-bit offsets into the data segment, not a segment and an offset: a function whose
// instructions address memory with 32-bit registers has them (Windows 95's USER: `mov eax, [bp+8] / mov ax, [eax+54h]`, its window
// structures past 64 KB of its data segment). In such a function every four-byte pointer is one, but those whose value goes through a
// segment: a SEGMENTOP's halves, the address of a load or store its instruction makes with 16-bit registers.
// The variable a value belongs to (none before the core has merged them: it throws).
const HighVariable* highOf(const Varnode* v) {
  return v != nullptr && v->hasHigh() ? v->getHigh() : nullptr;
}

class Near32 {
public:
  Near32(Architecture& m, Funcdata* fd, bool flat) {
    if (flat) return;
    std::vector<const Varnode*> segmented;
    for (auto it = fd->beginOpAlive(); it != fd->endOpAlive(); ++it) {
      const PcodeOp* op = *it;
      if (op->code() == CPUI_LOAD || op->code() == CPUI_STORE) {
        if (addressed32(m, op->getAddr())) any_ = true;
        else if (op->getIn(1)->getSize() == 4) segmented.push_back(op->getIn(1));
      } else if (op->code() == CPUI_SEGMENTOP) {
        if (op->getOut() != nullptr) segmented.push_back(op->getOut());
        for (int i = 1; i < op->numInput(); ++i) half(op->getIn(i), segmented, 0);
      } else if (op->code() == CPUI_INT_LEFT && op->getOut()->getSize() == 4 && op->getIn(1)->isConstant() && op->getIn(1)->getOffset() == 16) {
        // a segment put above an offset of 0: a far pointer to the segment's start (USER's 3:6CEA keeps the task it is given so, and declared __near32
        // it lost the segment; a 32-bit offset has its lower half added)
        const Varnode* out = op->getOut();
        bool alone = true;
        for (auto to = out->beginDescend(); to != out->endDescend(); ++to) alone = alone && ((*to)->code() == CPUI_COPY || (*to)->code() == CPUI_CAST || (*to)->code() == CPUI_INDIRECT || (*to)->code() == CPUI_MULTIEQUAL || (*to)->code() == CPUI_SUBPIECE);
        if (alone) segmented.push_back(out);
      }
    }
    if (!any_) return;
    std::set<const Varnode*> seen;
    while (!segmented.empty()) {
      const Varnode* v = segmented.back();
      segmented.pop_back();
      if (v->getSize() != 4 || v->isConstant() || v->isAnnotation() || !seen.insert(v).second) continue;
      if (const HighVariable* h = highOf(v); h != nullptr && segmented_.insert(h).second)
        for (int i = 0; i < h->numInstances(); ++i) segmented.push_back(h->getInstance(i));
      if (!v->isWritten()) continue;
      const PcodeOp* def = v->getDef();
      switch (def->code()) {
      case CPUI_COPY: case CPUI_CAST: case CPUI_INDIRECT: case CPUI_PTRADD: case CPUI_PTRSUB: case CPUI_INT_ADD:
        segmented.push_back(def->getIn(0));
        break;
      case CPUI_MULTIEQUAL:
        for (int i = 0; i < def->numInput(); ++i) segmented.push_back(def->getIn(i));
        break;
      default: break;
      }
    }
  }
  // The four-byte value a segment or an offset is a half of, the offset with something added or not.
  static void half(const Varnode* v, std::vector<const Varnode*>& out, int depth) {
    if (v->getSize() != 2 || !v->isWritten() || depth > 6) return;
    const PcodeOp* def = v->getDef();
    if (def->code() == CPUI_SUBPIECE) out.push_back(def->getIn(0));
    else if (def->code() == CPUI_COPY || def->code() == CPUI_CAST || def->code() == CPUI_INT_ADD || def->code() == CPUI_PTRADD || def->code() == CPUI_PTRSUB || def->code() == CPUI_INDIRECT) half(def->getIn(0), out, depth + 1);
  }
  bool any() const { return any_; }
  bool is(const HighVariable* h) const { return any_ && (h == nullptr || segmented_.count(h) == 0); }
  // A declared variable: one nothing has whole is no 32-bit offset, which is loaded whole -- its halves are read apart, an offset and a segment
  // (USER's 9:0AEC, `mov di, [bp+4] / mov es, [bp+6]`: declared __near32, its cast to a far pointer was one to its place in DS). One variable may be
  // several of the core's: a far pointer in one of them is one in all (USER's 3:6CEA)
  bool declared(const std::vector<const HighVariable*>& parts) const {
    return !parts.empty() && std::all_of(parts.begin(), parts.end(), [&](const HighVariable* h) { return is(h); });
  }
private:
  // Does the instruction there address memory with 32-bit registers (an address-size prefix, in 16-bit code)?
  static bool addressed32(Architecture& m, const Address& a) {
    if (a.isInvalid() || a.getSpace()->getType() != IPTR_PROCESSOR) return false;
    uint1 b[8] = {};
    try { m.loader->loadFill(b, 8, a); } catch (LowlevelError&) { return false; }
    for (uint1 c : b) {
      if (c == 0x67) return true;
      if (c != 0x66 && c != 0x26 && c != 0x2e && c != 0x36 && c != 0x3e && c != 0x64 && c != 0x65 && c != 0xf0 && c != 0xf2 && c != 0xf3) return false;
    }
    return false;
  }
  bool any_ = false;
  std::set<const HighVariable*> segmented_;
};

// `seg`: the segment a near pointer of this type is an offset in, as L2 writes it (what it points to is a near pointer of C's: in DS).
std::string l2Type(Datatype* t, bool flat, int depth = 0, bool near32 = false, const std::string& in = "\"ds\"") {
  if (t == nullptr || depth > 32) return "{\"kind\":\"class\",\"name\":\"undefined\"}";
  int n = (int)t->getSize();
  switch (t->getMetatype()) {
  case TYPE_VOID: return "{\"kind\":\"void\"}";
  case TYPE_BOOL: return "{\"kind\":\"bool\"}";
  case TYPE_FLOAT: return n == 4 ? "{\"kind\":\"f32\"}" : n == 8 ? "{\"kind\":\"f64\"}" : "{\"kind\":\"f80\"}";
  case TYPE_INT:
  case TYPE_UINT: {
    bool u = t->getMetatype() == TYPE_UINT;
    if (n == 1 && t->getName().find("char") != std::string::npos)
      return std::string("{\"kind\":\"char\",\"signed\":") + (u ? "false" : "true") + "}";
    if (n == 1 || n == 2 || n == 4 || n == 8)
      return "{\"kind\":\"" + std::string(u ? "u" : "i") + std::to_string(n * 8) + "\"}";
    break;
  }
  case TYPE_PTR: {
    Datatype* to = ((TypePointer*)t)->getPtrTo();
    std::string space = flat ? "flat" : n == 4 ? (near32 ? "near32" : "far") : "near";
    if (to != nullptr && to->getMetatype() == TYPE_CODE)
      return "{\"kind\":\"fnptr\",\"space\":\"" + (space == "near32" ? "far" : space) + "\",\"fn\":{\"kind\":\"fn\",\"conv\":\"cdecl\","
             "\"params\":[],\"result\":{\"at\":\"none\"}}}";
    std::string seg = (!flat && n == 2) ? ",\"seg\":" + in : "";
    return "{\"kind\":\"ptr\",\"space\":\"" + space + "\"" + seg + ",\"to\":" + l2Type(to, flat, depth + 1, near32) + "}";
  }
  case TYPE_ARRAY: {
    TypeArray* a = (TypeArray*)t;
    return "{\"kind\":\"array\",\"elem\":" + l2Type(a->getBase(), flat, depth + 1) +
           ",\"count\":" + std::to_string(a->numElements()) + "}";
  }
  case TYPE_STRUCT: {
    TypeStruct* s = (TypeStruct*)t;
    std::string f;
    for (auto it = s->beginField(); it != s->endField(); ++it) {
      if (!f.empty()) f += ",";
      f += "{\"name\":" + jsonText(it->name) + ",\"offset\":" + std::to_string(it->offset) +
           ",\"type\":" + l2Type(it->type, flat, depth + 1) + "}";
    }
    return "{\"kind\":\"record\",\"name\":" + jsonText(t->getDisplayName()) + ",\"role\":\"struct\",\"size\":" +
           std::to_string(n) + ",\"packed\":true,\"fields\":[" + f + "]}";
  }
  default: break;
  }
  // (what has no L2 kind of its own: a nominal type by the name PrintC prints for it -- a type with
  // no name, a 3-byte one, by PrintC::genericTypeName's: unkint3, unkbyte3, BADSPACEBASE)
  std::string name = t->getDisplayName();
  if (name.empty()) {
    switch (t->getMetatype()) {
    case TYPE_INT: name = "unkint" + std::to_string(n); break;
    case TYPE_UINT: name = "unkuint" + std::to_string(n); break;
    case TYPE_UNKNOWN: name = "unkbyte" + std::to_string(n); break;
    case TYPE_FLOAT: name = "unkfloat" + std::to_string(n); break;
    case TYPE_SPACEBASE: name = "BADSPACEBASE"; break;
    default: name = "BADTYPE"; break;
    }
  }
  return "{\"kind\":\"class\",\"name\":" + jsonText(name) + "}";
}

// The variable a name of the function's own is, where its code has one (nullptr where not).
std::vector<const HighVariable*> symbolHighs(Funcdata* fd, const Symbol* s) {
  std::vector<const HighVariable*> out;
  for (auto it = fd->beginLoc(); it != fd->endLoc(); ++it) {
    const Varnode* v = *it;
    if (v->isAnnotation() || v->isConstant()) continue;
    const HighVariable* h = highOf(v);
    if (h != nullptr && h->getSymbol() == s && std::find(out.begin(), out.end(), h) == out.end()) out.push_back(h);
  }
  return out;
}
std::vector<const HighVariable*> parameterHighs(Funcdata* fd, int i, int size = 4) {
  ProtoParameter* q = fd->getFuncProto().getParam(i);
  if (q == nullptr || q->getType() == nullptr || q->getType()->getMetatype() != TYPE_PTR || q->getType()->getSize() != size) return {};
  const SymbolEntry* e = fd->getScopeLocal()->queryContainer(q->getAddress(), q->getSize(), Address());
  return e != nullptr && e->getSymbol() != nullptr ? symbolHighs(fd, e->getSymbol()) : std::vector<const HighVariable*>();
}

std::string l2Location(Architecture& m, const Address& a, int size) {
  if (a.isInvalid()) return "\"none\"";
  AddrSpace* sp = a.getSpace();
  if (sp->getType() == IPTR_SPACEBASE) {                 // the stack: the offset from the entry SP, signed
    int bits = 8 * (int)sp->getAddrSize();
    long long off = (long long)a.getOffset();
    if (bits < 64 && ((off >> (bits - 1)) & 1)) off -= 1ll << bits;
    return "{\"stack\":" + std::to_string(off) + "}";
  }
  if (sp->getType() == IPTR_PROCESSOR) {
    std::string r = m.translate->getRegisterName(sp, a.getOffset(), size);
    if (!r.empty()) return "{\"reg\":" + jsonText(r) + "}";
    if (size == 4 && !m.translate->getRegisterName(sp, a.getOffset() + 2, 2).empty())
      return "{\"regs\":[" + jsonText(m.translate->getRegisterName(sp, a.getOffset() + 2, 2)) + "," +
             jsonText(m.translate->getRegisterName(sp, a.getOffset(), 2)) + "]}";
  }
  return "\"none\"";
}

std::string l2Function(Architecture& m, Funcdata* fd, bool flat, const Near32& near32,
                       const std::function<std::string(const std::vector<const HighVariable*>&)>& segment) {
  const FuncProto& p = fd->getFuncProto();
  std::string model = p.getModelName();
  std::string conv = model.find("cdecl") != std::string::npos ? "cdecl"
                   : model.find("pascal") != std::string::npos ? "pascal"
                   : model.find("stdcall") != std::string::npos ? "stdcall"
                   : model.find("fastcall") != std::string::npos ? "fastcall"
                   : model.find("thiscall") != std::string::npos ? "thiscall" : "register";
  std::string distance = flat ? "flat" : model.find("far") != std::string::npos ? "far" : "near";
  int ret = flat ? 4 : distance == "far" ? 4 : 2;
  int xp = p.getExtraPop();
  std::string pops = xp == ProtoModel::extrapop_unknown ? "null" : std::to_string(xp - ret);
  std::string params;
  for (int i = 0; i < p.numParams(); ++i) {
    ProtoParameter* q = p.getParam(i);
    if (!params.empty()) params += ",";
    params += "{\"name\":" + jsonText(q->getName()) + ",\"type\":" + l2Type(q->getType(), flat, 0, near32.declared(parameterHighs(fd, i)), segment(parameterHighs(fd, i, 2))) +
              ",\"at\":" + l2Location(m, q->getAddress(), q->getType() ? (int)q->getType()->getSize() : 0) + "}";
  }
  ProtoParameter* o = p.getOutput();
  Datatype* ot = o ? o->getType() : nullptr;
  std::string result = (ot == nullptr || ot->getMetatype() == TYPE_VOID)
      ? "{\"at\":\"none\"}"
      : "{\"type\":" + l2Type(ot, flat, 0, near32.any()) + ",\"at\":" + l2Location(m, o->getAddress(), (int)ot->getSize()) + "}";
  std::string fn = "{\"kind\":\"fn\",\"conv\":\"" + conv + "\",\"distance\":\"" + distance + "\",\"pops\":" + pops +
                   ",\"params\":[" + params + "],\"result\":" + result + ",\"variadic\":" +
                   (p.isDotdotdot() ? "true" : "false") + "}";
  // (where it is in the original: a 16-bit function by segment and offset -- the description gives
  // segment n the made-up selector 6803h + 8(n-1), core16_types.hpp -- a 32-bit one by its address)
  uint64_t va = fd->getAddress().getOffset();
  std::string origin = flat ? "{\"module\":\"\",\"va\":" + std::to_string(va) + "}"
      : "{\"module\":\"\",\"segment\":" + std::to_string((((va >> 16) & 0xFFFF) - 0x6803) / 8 + 1) +
        ",\"offset\":" + std::to_string(va & 0xFFFF) + "}";
  return "{\"node\":\"MethodDecl\",\"name\":" + jsonText(fd->getName()) + ",\"kind\":\"function\"," +
         "\"sym\":{\"kind\":\"function\",\"name\":" + jsonText(fd->getName()) + ",\"static\":true,\"type\":" + fn + "}," +
         "\"ret\":" + (ot == nullptr ? std::string("{\"kind\":\"void\"}") : l2Type(ot, flat)) +
         // the convention's word where PrintC writes one in the declaration (a model other than
         // the default): a modifier of the declaration as written
         (p.printModelInDecl() ? ",\"mods\":[" + jsonText(p.getModelName()) + "]" : std::string()) +
         ",\"origin\":" + origin + "}";
}

// PrintIR, second stage: the function's body as L2 -- the statements and expressions PrintC
// prints, from the same walk. PrintL2 is PrintC with its output thrown away: the block emitters
// are PrintC's own, made to build statement nodes, and every expression is read off the core's
// expression stack as PrintC places its operators and leaves (the placeOp/placeAtom hooks,
// docs/design/decompiler-fork.md C19), so casts, fields, array indexing and negated conditions are PrintC's
// choices. What has no L2 node yet becomes Unsupported with the C token it was.
class PrintL2 : public PrintC {
  struct Tree {
    const OpToken* tok = nullptr;          // an operator; else a leaf
    const PcodeOp* op = nullptr;
    std::string name;                      // a leaf's printed text
    int atype = -1;                        // a leaf's PrintLanguage::tagtype
    const Varnode* vn = nullptr;
    const Datatype* ct = nullptr;          // a cast's type, as PrintC pushed it
    const PcodeOp* access = nullptr;       // the LOAD or STORE this stands for
    std::vector<std::unique_ptr<Tree>> kids;
  };
  struct Item {                            // one statement, or the condition a branch tests
    std::string stmt, expr;
    bool cond = false;
    std::set<uintb> at;                    // the instructions it was made from (their addresses)
    bool comment = false;                  // a Comment statement
  };
  std::vector<std::string> header_;                 // the function's header comments (its warnings), JSON strings
  std::ostringstream sink_;
  std::vector<std::pair<Tree*, int>> stack_;        // operators waiting for operands, and how many they have
  std::unique_ptr<Tree> open_;                      // the expression being placed
  std::vector<std::unique_ptr<Tree>> done_;         // expressions completed since the last take()
  std::vector<std::vector<Item>> lists_;            // statement lists being built, innermost last
  bool flat_;
  const Near32* near32_;                            // which of its four-byte pointers are 32-bit offsets
  int unsupported_ = 0;
  Tree* cast_ = nullptr;                            // the cast operator placed last, waiting for its type
  std::map<const PcodeOp*, const PcodeOp*> accesses_;   // the operation whose operator stands for a LOAD or STORE, until it is placed

  void complete(void) {
    while (!stack_.empty()) {
      auto& top = stack_.back();
      if (++top.second < top.first->tok->stage) return;
      stack_.pop_back();
    }
    done_.push_back(std::move(open_));
  }
  void attach(std::unique_ptr<Tree> t) {
    Tree* raw = t.get();
    if (stack_.empty()) open_ = std::move(t);
    else stack_.back().first->kids.push_back(std::move(t));
    if (raw->tok != nullptr && raw->tok->stage > 0) stack_.push_back({raw, 0});
    else complete();
  }

 public:
  explicit PrintL2(Architecture* g, bool flat, const Near32& near32) : PrintC(g), flat_(flat), near32_(&near32) {
    delete emit;                                              // (unbuffered: no line is ever ended, and the
    emit = new EmitNoMarkup();                                //  pretty printer's token buffer would fill)
    setOutputStream(&sink_);
    initializeFromArchitecture();
    adjustTypeOperators();
  }
  int unsupported(void) const { return unsupported_; }
  const std::vector<std::string>& header(void) const { return header_; }

  // A comment, where PrintC writes one (emitCommentFuncHeader, emitCommentGroup,
  // emitCommentBlockTree): one of the header's (indent 0 or 1), or a Comment statement in the
  // list being built, at its place among the statements.
  void emitLineComment(int4 indent, const Comment* comm) override {
    std::string text = jsonText(comm->getText());
    if (indent >= 0) header_.push_back(text);
    else if (!lists_.empty()) {
      // (and the instruction it is attached to, as its origin -- not the Item's, which a condition's
      // comma list would take for one of its own instructions)
      std::set<uintb> at;
      const AddrSpace* sp = comm->getAddr().getSpace();
      if (sp != nullptr && sp->getType() == IPTR_PROCESSOR) at.insert(comm->getAddr().getOffset());
      lists_.back().push_back({"{\"node\":\"Comment\"" + origin(at) + ",\"text\":" + text + "}", "", false, {}, true});
    }
    comm->setEmitted(true);
  }

  void placeOp(const OpToken* tok, const PcodeOp* op) override {
    auto t = std::make_unique<Tree>();
    t->tok = tok;
    t->op = op;
    if (spell_ != nullptr) {
      // (a case label being spelled: an operator PrintC puts before its number -- the cast it
      // gives a label of a pointer type, `case (T *)0x8:` -- is kept aside, never in the
      // expression being built: there it waited for operands and took the statements after
      // the switch as its own, which became Unsupported)
      if (spellType_) return;                         // (the cast's type, written out: `*`)
      spellCast_ = tok->type == OpToken::presurround ? t.get() : nullptr;
      spellOps_.push_back(std::move(t));
      return;
    }
    cast_ = tok->type == OpToken::presurround ? t.get() : nullptr;
    // (a STORE's assignment has the STORE for its op too: the access is its target's)
    if (auto it = accesses_.find(op); op != nullptr && it != accesses_.end() && !(tok->type == OpToken::binary && tok->print1 == "=")) {
      t->access = it->second;
      accesses_.erase(it);
    }
    attach(std::move(t));
  }
  // A read or write of memory is written `*p`, or by the member or element of the pointer's own operation (PrintC::opLoad): the first
  // operator either of them places stands for it.
  void access(const PcodeOp* op) {
    const Varnode* a = op->getIn(1);
    const PcodeOp* place = op;
    if (checkArrayDeref(a) && !isSet(force_pointer)) {
      place = a->getDef();
      if (place->code() == CPUI_SEGMENTOP) place = place->getIn(2)->getDef();
    }
    accesses_[place] = op;
  }
  void opLoad(const PcodeOp* op) override {
    access(op);
    PrintC::opLoad(op);
  }
  void opStore(const PcodeOp* op) override {
    access(op);
    PrintC::opStore(op);
  }
  void pushType(const Datatype* ct) override {
    if (spell_ != nullptr) {
      if (spellCast_ != nullptr && spellCast_->ct == nullptr) spellCast_->ct = ct;
      spellCast_ = nullptr;
      spellType_ = true;
      PrintC::pushType(ct);
      spellType_ = false;
      return;
    }
    // (only while that cast is still waiting for its operands: compared, never followed, before)
    if (cast_ != nullptr && !stack_.empty() && stack_.back().first == cast_ && cast_->ct == nullptr) cast_->ct = ct;
    cast_ = nullptr;
    PrintC::pushType(ct);
  }
  std::vector<std::unique_ptr<Tree>> spellOps_;     // the operators placed while a label was spelled
  Tree* spellCast_ = nullptr;
  bool spellType_ = false;                          // inside that cast's pushType
  std::string* spell_ = nullptr;                    // set: the next leaf is only read for its text
  void placeAtom(const Atom& a) override {
    if (spell_ != nullptr) {
      if (!spellType_) *spell_ = a.name;              // (not the name of the cast's type)
      return;
    }
    auto t = std::make_unique<Tree>();
    t->name = a.name;
    t->atype = a.type;
    t->op = a.op;
    if (a.type == vartoken) t->vn = a.ptr_second.vn;
    attach(std::move(t));
  }

  // ------------------------------------------------------------------------------- expressions
  std::string type(const Datatype* t, const HighVariable* h = nullptr) { return l2Type(const_cast<Datatype*>(t), flat_, 0, near32_->is(h), segment(t, h)); }
  // Of a 32-bit call through a pointer, the convention of a callee that takes its object in ECX, or its first two arguments in ECX and EDX; empty: another.
  static std::string registerCall(const PcodeOp* op) {
    if (op == nullptr || op->code() != CPUI_CALLIND) return {};
    if (op->getParent()->getFuncdata()->getArch()->getDefaultCodeSpace()->getAddrSize() != 4) return {};   // (64-bit Windows calls its one convention __fastcall)
    const FuncCallSpecs* fc = op->getParent()->getFuncdata()->getCallSpecs(op);
    if (fc == nullptr || !fc->hasModel()) return {};
    return fc->getModelName() == "__thiscall" ? "thiscall" : fc->getModelName() == "__fastcall" ? "fastcall" : "";
  }
  // What it is called through, `**(code **)x`, said to be a pointer to such a function: in its cast -- or, where it has none of its own
  // (a variable), in one put before it.
  std::string asMethod(std::string target, const std::string& convention) const {
    static const std::string kNode = "{\"node\":\"", kUnary = kNode + "Unary\"", kParen = kNode + "Paren\"", kCast = kNode + "Cast\"", kConv = "\"conv\":\"cdecl\"", kX = "\"x\":";
    size_t at = 0;
    size_t first = std::string::npos;   // (the first `*`)
    while (target.compare(at, kUnary.size(), kUnary) == 0 || target.compare(at, kParen.size(), kParen) == 0) {
      if (first == std::string::npos && target.compare(at, kUnary.size(), kUnary) == 0) first = at;
      const size_t x = target.find(kX + kNode, at);
      if (x == std::string::npos) return target;
      at = x + kX.size();
      if (target.compare(at, kCast.size(), kCast) == 0) {
        const size_t end = target.find(kX + kNode, at);
        if (end == std::string::npos || target.find(kConv, at) > end) break;
        for (size_t c = target.find(kConv); c < end; c = target.find(kConv, c)) target.replace(c, kConv.size(), "\"conv\":\"" + convention + "\"");
        return target;
      }
    }
    if (first == std::string::npos) return target;
    const size_t x = target.find(kX + kNode, first);
    const std::string to = "{\"kind\":\"fnptr\",\"space\":\"flat\",\"fn\":{\"kind\":\"fn\",\"conv\":\"" + convention + "\",\"params\":[],\"result\":{\"at\":\"none\"}}}";
    return target.substr(0, x) + kX + kCast + ",\"type\":" + to + "," + target.substr(x) + "}";
  }
  std::string unsupported(const std::string& kind, const std::string& raw) {
    ++unsupported_;
    return "{\"node\":\"Unsupported\",\"kind\":" + jsonText(kind) + ",\"raw\":" + jsonText(raw) + "}";
  }
  std::string sym(const std::string& kind, const std::string& name) {
    return "{\"kind\":\"" + kind + "\",\"name\":" + jsonText(name) + "}";
  }
  // a constant's type as read where it is: its variable's -- or, for one with no variable (a
  // constant the printer made up, as PowerPC's code has), its own
  static const Datatype* readType(const Varnode* vn, const PcodeOp* op) {
    HighVariable* h = nullptr;
    try { h = vn->getHigh(); } catch (LowlevelError&) { return vn->getType(); }
    if (h->getType()->needsResolution() && (op == nullptr || op->getSlot(vn) >= op->numInput())) return h->getType();
    return vn->getHighTypeReadFacing(op);
  }
  // A text as PrintC spells it (`"\x03\t"`): the characters it stands for, and the spelling, whose `\x03` ends where the byte does (`"\x03""ab"`, for C takes
  // every digit that follows). Written from the characters alone, a text the code stores piece by piece (`builtin_strncpy`) had its backslashes twice.
  static std::string characters(const std::string& spelled, std::string& text) {
    std::ostringstream out;
    text.clear();
    const std::size_t end = spelled.size() - 1;
    for (std::size_t i = 1; i < end; ++i) {
      if (spelled[i] != '\\' || i + 1 >= end) { out << spelled[i]; text += spelled[i]; continue; }
      const char c = spelled[++i];
      text += '\\';
      text += c;
      if (c == 'x') {
        std::string digits;
        while (i + 1 < end && std::isxdigit((unsigned char)spelled[i + 1]) != 0 && digits.size() < 2) digits += spelled[++i];
        text += digits;
        if (i + 1 < end && std::isxdigit((unsigned char)spelled[i + 1]) != 0) text += "\"\"";
        if (!digits.empty()) StringManager::writeUtf8(out, (int4)std::stoul(digits, nullptr, 16));
        continue;
      }
      static const std::string kLetters = "abtnvfr0", kMeant("\a\b\t\n\v\f\r\0", 8);
      const std::size_t which = kLetters.find(c);
      out << (which == std::string::npos ? c : kMeant[which]);
    }
    text = '"' + text + '"';
    return out.str();
  }
  std::string lit(const Tree& t) {
    const Varnode* vn = t.vn;
    std::string ty = (vn != nullptr) ? ",\"type\":" + type(readType(vn, t.op), highOf(vn)) : "";
    // and PrintC's spelling of it (base, a U suffix, a character escape), which the C back end prints
    if (!t.name.empty() && t.name[0] != '"') ty += ",\"text\":" + jsonText(t.name);
    if (t.name.size() > 1 && t.name[0] == '"' && t.name.back() == '"') {
      std::string text;
      const std::string value = characters(t.name, text);
      return "{\"node\":\"Lit\"" + ty + ",\"value\":" + jsonText(value) + (text == t.name && text.find('\\') == std::string::npos ? "" : ",\"text\":" + jsonText(text)) + "}";
    }
    if (!t.name.empty() && t.name[0] == '"')         // (one cut short, and the comment that says so)
      return "{\"node\":\"Lit\"" + ty + ",\"value\":" + jsonText(t.name.substr(1, t.name.size() - 2)) + "}";
    if (vn != nullptr && vn->isConstant()) {
      const Datatype* ct = readType(vn, t.op);
      if (ct->getMetatype() == TYPE_BOOL)
        return "{\"node\":\"Lit\"" + ty + ",\"value\":" + (vn->getOffset() ? "true" : "false") + "}";
      if (ct->getMetatype() != TYPE_FLOAT) {
        uintb v = vn->getOffset();
        int bits = 8 * vn->getSize();
        if (ct->getMetatype() == TYPE_INT && bits < 64 && ((v >> (bits - 1)) & 1))
          return "{\"node\":\"Lit\"" + ty + ",\"value\":" + std::to_string((long long)v - (1ll << bits)) + "}";
        return "{\"node\":\"Lit\"" + ty + ",\"value\":" + std::to_string((unsigned long long)v) + "}";
      }
      // (`-NAN`, an INFINITY: C before 1999 has no word for them, and which of the NANs it is counts: its bits. OPENGL32 of Windows NT 4)
      if (flat_ && isFloat(ct) && (t.name.find("NAN") != std::string::npos || t.name.find("INFINITY") != std::string::npos)) {
        const std::string bits = std::to_string((unsigned long long)vn->getOffset());
        return "{\"node\":\"Cast\",\"conv\":\"bitcast\",\"type\":" + type(ct) + ",\"x\":{\"node\":\"Lit\",\"type\":" + type(baseType(ct->getSize(), TYPE_UINT)) + ",\"value\":" + bits + "}}";
      }
    }
    return "{\"node\":\"Lit\"" + ty + ",\"value\":" + jsonText(t.name) + "}";
  }
  std::string leaf(const Tree& t) {
    switch (t.atype) {
    case vartoken: {
      const Varnode* vn = t.vn;
      if (vn != nullptr && vn->isConstant() && t.name.rfind("iRam", 0) == 0)   // (an import's slot, read: PrintC::push_integer)
        return "{\"node\":\"Name\",\"type\":" + type(readType(vn, t.op), highOf(vn)) + ",\"sym\":" + sym("global", t.name) + "}";
      if (vn != nullptr && (vn->isConstant() || vn->isAnnotation())) return lit(t);
      if (!t.name.empty() && (t.name[0] == '"' || t.name[0] == '\'' || std::isdigit((unsigned char)t.name[0])))
        return lit(t);
      std::string kind = "local";
      Symbol* s = (vn != nullptr && vn->getHigh() != nullptr) ? vn->getHigh()->getSymbol() : nullptr;
      if (s != nullptr && s->getCategory() == Symbol::function_parameter) kind = "param";
      else if (s != nullptr && s->getScope() != nullptr && s->getScope()->isGlobal()) kind = "global";
      // (the name of an array by itself is the array, whatever the core's variable is for the element read or written: `apsStack_14[0]`)
      const bool array = s != nullptr && s->getType() != nullptr && s->getType()->getMetatype() == TYPE_ARRAY && t.name == s->getDisplayName();
      std::string ty = array ? ",\"type\":" + type(s->getType())
                       : (vn != nullptr && vn->getHigh() != nullptr) ? ",\"type\":" + type(vn->getHigh()->getType(), vn->getHigh()) : "";
      return "{\"node\":\"Name\"" + ty + ",\"sym\":" + sym(kind, t.name) + "}";
    }
    case functoken:
    case optoken:
      return "{\"node\":\"Name\",\"sym\":" + sym("function", t.name) + "}";
    case fieldtoken:
      return "{\"node\":\"Name\",\"sym\":" + sym("field", t.name) + "}";
    case syntax:                                              // a number PrintC writes as plain text
      if (!t.name.empty() && std::all_of(t.name.begin(), t.name.end(), [](char c) { return std::isdigit((unsigned char)c); }))
        return "{\"node\":\"Lit\",\"value\":" + t.name + "}";
      if (!t.name.empty()) {
        // (and one past 9, which PrintC writes in hexadecimal, or below 0: an array's constant
        // index, `auStack_40c[0xb]` -- COMCTL32's sub_02C195 -- its value and its spelling)
        bool neg = t.name[0] == '-';
        std::string digits = t.name.substr(neg ? 1 : 0);
        bool hex = digits.size() > 2 && digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X');
        std::string body = hex ? digits.substr(2) : digits;
        if (!body.empty() && body.size() <= 16 && (hex || neg) &&
            std::all_of(body.begin(), body.end(), [hex](char c) {
              return hex ? std::isxdigit((unsigned char)c) != 0 : std::isdigit((unsigned char)c) != 0; })) {
          unsigned long long v = std::stoull(body, nullptr, hex ? 16 : 10);
          return "{\"node\":\"Lit\",\"value\":" + (neg ? "-" : std::string()) + std::to_string(v) +
                 ",\"text\":" + jsonText(t.name) + "}";
        }
      }
      return unsupported("syntax", t.name);
    default:
      return unsupported("token", t.name);
    }
  }
  // the arguments of a call: the comma operators PrintC joins them with, flattened
  void args(const Tree& t, std::vector<std::string>& out, const OpToken* parent, const PcodeOp* op) {
    if (t.tok != nullptr && t.tok->type == OpToken::binary && t.tok->print1 == ",") {
      for (auto& k : t.kids) args(*k, out, t.tok, op);
      return;
    }
    if (t.tok == nullptr && t.atype == blanktoken) return;      // f(): no arguments
    out.push_back(operand(t, op, parent));
  }
  // Does PrintC bracket the operand of a hidden function (an extension it does not print) placed
  // under `parent`? Its rule (PrintLanguage::parentheses, hiddenfunction): an operator beside a
  // binary or prefix one of no lower precedence is bracketed -- also the same associative one,
  // `(a & 0xcff) & 0xffffff03` where a ZEXT lies between -- which the tree alone would not show.
  static bool hiddenBrackets(const OpToken* parent, const Tree& kid) {
    if (kid.tok == nullptr) return false;                      // (a leaf is never bracketed)
    if (parent == nullptr) return true;
    if (parent->type != OpToken::binary && parent->type != OpToken::unary_prefix) return false;
    return parent->precedence >= kid.tok->precedence;
  }
  // ---- the segment a near pointer is an offset in
  // The segment a SEGMENTOP's first half names, as L2 writes it; "" for one that is a value of its own (a far pointer's).
  std::string segmentText(const Varnode* s) const {
    if (s->isConstant()) {
      const uintb v = s->getOffset();
      if (dataSegmentKnown && v == dataSegment) return "\"ds\"";
      return v >= 0x6803 && v < 0x7003 && (v & 7) == 3 ? "{\"module_segment\":" + std::to_string((v - 0x6803) / 8 + 1) + "}" : std::string();
    }
    return enteredSegment(s, "DS") ? "\"ds\"" : enteredSegment(s, "SS") ? "\"ss\"" : "";
  }
  std::map<const HighVariable*, std::string> segments_;   // of the near pointers something is read or written through; "unknown": through several
  std::map<const HighVariable*, bool> frame_;             // of the others: is it always an address in the stack?
  // Every read and write of the function shown to the pointers its address is made from.
  void findSegments(Funcdata* fd) {
    if (flat_) return;
    for (auto it = fd->beginOpAlive(); it != fd->endOpAlive(); ++it) {
      const PcodeOp* op = *it;
      if (op->code() != CPUI_SEGMENTOP) continue;
      const std::string seg = segmentText(op->getIn(1));
      if (seg.empty()) continue;
      std::vector<const Varnode*> todo{op->getIn(2)};
      std::set<const Varnode*> seen;
      while (!todo.empty()) {
        const Varnode* v = todo.back();
        todo.pop_back();
        if (v->getSize() != 2 || v->isConstant() || v->isAnnotation() || !seen.insert(v).second) continue;
        if (const HighVariable* h = highOf(v); h != nullptr) {
          const auto [at, first] = segments_.emplace(h, seg);
          // (its other values are other pointers, which this read is not made from: a variable that walks a text of the data and later one of the stack made
          // each pointer that was ever set to it one of both, NETDI's 13:1186)
          if (!first && at->second != seg) at->second = "\"unknown\"";
        }
        if (!v->isWritten()) continue;
        const PcodeOp* def = v->getDef();
        switch (def->code()) {
        case CPUI_COPY: case CPUI_CAST: case CPUI_INDIRECT: case CPUI_PTRADD: case CPUI_PTRSUB: case CPUI_INT_ADD:
          todo.push_back(def->getIn(0));
          break;
        case CPUI_MULTIEQUAL:
          for (int i = 0; i < def->numInput(); ++i) todo.push_back(def->getIn(i));
          break;
        default: break;
        }
      }
    }
  }
  std::string segment(const Datatype* t, const HighVariable* h) {
    if (flat_ || h == nullptr || t == nullptr || t->getMetatype() != TYPE_PTR || t->getSize() != 2) return "\"ds\"";
    if (const auto at = segments_.find(h); at != segments_.end()) return at->second;
    const auto [at, first] = frame_.emplace(h, false);
    if (first) {
      bool all = h->numInstances() > 0;
      for (int i = 0; all && i < h->numInstances(); ++i) all = h->getInstance(i)->getSize() == 2 && frameAddress(h->getInstance(i));
      at->second = all;
    }
    return at->second ? "\"ss\"" : "\"ds\"";
  }
  // of a declared variable, which may be several of the core's
  std::string segment(const std::vector<const HighVariable*>& parts) {
    std::string out;
    for (const HighVariable* h : parts) {
      const std::string one = h->getType() != nullptr ? segment(h->getType(), h) : "\"ds\"";
      if (!out.empty() && out != one) return "\"unknown\"";
      out = one;
    }
    return out.empty() ? "\"ds\"" : out;
  }
  // The address the operation gives that joins a near pointer to its segment, where `a` is that address cast, or one step on in what it points to
  // (`*(int *)a1`, `p->f_2`). A pointer kept in a variable with its segment is a far one, whatever that segment is.
  static const Varnode* joined(const Varnode* a) {
    while (a->isWritten() && a->isImplied() && a->getDef()->getIn(0)->getSize() == a->getSize() &&
           (a->getDef()->code() == CPUI_CAST || a->getDef()->code() == CPUI_COPY || a->getDef()->code() == CPUI_PTRSUB || a->getDef()->code() == CPUI_PTRADD))
      a = a->getDef()->getIn(0);
    return a;
  }
  // The value a LOAD or STORE moves, given it or the operation that makes the address only it uses; null for any other.
  static const HighVariable* movedHigh(const PcodeOp* op) {
    while (op != nullptr && (op->code() == CPUI_CAST || op->code() == CPUI_SEGMENTOP)) {
      const Varnode* a = op->getOut();
      op = a->loneDescend();
      if (op != nullptr && op->code() == CPUI_STORE && op->getIn(1) != a) return nullptr;   // (the address itself is what is stored)
    }
    const Varnode* v = op == nullptr ? nullptr : op->code() == CPUI_LOAD ? op->getOut() : op->code() == CPUI_STORE ? op->getIn(2) : nullptr;
    return v != nullptr ? highOf(v) : nullptr;
  }
  static const Datatype* castType(const Tree& t) { return t.ct != nullptr ? t.ct : t.op->getOut()->getHighTypeDefFacing(); }
  // The segment of a near pointer that is only cast (`(char *)a1`, read through); "" for any other value, and where the address is written whole, MK_FP(s, o).
  std::string castSegment(const Tree& t) const {
    if (flat_ || t.op == nullptr) return "";
    const bool access = t.op->code() == CPUI_STORE || (t.op->code() == CPUI_LOAD && t.ct != nullptr);   // (a cast PrintC gives the address where it writes the access)
    const Varnode* a = access ? t.op->getIn(1) : t.op->getOut();
    if (a == nullptr || a->getSize() != 4 || (!access && !a->isImplied()) || (access && t.ct == nullptr) || castType(t)->getMetatype() != TYPE_PTR) return "";
    a = joined(a);
    if (!a->isWritten() || a->getDef()->code() != CPUI_SEGMENTOP) return "";
    const std::function<bool(const Tree&)> whole = [&](const Tree& n) {
      if (n.tok != nullptr && n.op == a->getDef() && n.tok->print1 == "(" && n.tok->type != OpToken::presurround) return true;
      for (const auto& kid : n.kids)
        if (whole(*kid)) return true;
      return false;
    };
    return whole(t) ? "" : segmentText(a->getDef()->getIn(1));
  }
  // What a LOAD or STORE is (docs/design/l2.md, "Reads and writes"): its bytes, and in 16-bit code the segment its instruction uses.
  std::string accessed(const Tree& t) {
    if (t.access == nullptr) {
      // (an array of the frame read whole as one number: PrintC::opTypeCast's `*(uint4 *)a`)
      const bool whole = t.op != nullptr && t.op->code() == CPUI_CAST && t.tok->type == OpToken::unary_prefix && t.tok->print1 == "*";
      return !whole ? "" : ",\"access\":{\"bytes\":" + std::to_string(t.op->getIn(0)->getSize()) +
                               (flat_ ? ",\"space\":\"flat\"}" : ",\"space\":\"near\",\"segment\":\"ss\"}");
    }
    const PcodeOp* op = t.access;
    const Varnode* a = op->getIn(1);
    const int bytes = op->code() == CPUI_LOAD ? op->getOut()->getSize() : op->getIn(2)->getSize();
    const std::string head = ",\"access\":{\"bytes\":" + std::to_string(bytes) + ",\"space\":";
    if (flat_) return head + "\"flat\"}";
    const auto near = [&](const std::string& segment) { return head + "\"near\",\"segment\":" + segment + "}"; };
    a = joined(a);
    if (!a->isWritten() || a->getDef()->code() != CPUI_SEGMENTOP) {
      if (a->getSize() != 4) return near("\"unknown\"");
      return head + (near32_->is(highOf(a)) ? "\"near32\"}" : "\"far\"}");
    }
    const std::string seg = segmentText(a->getDef()->getIn(1));
    return seg.empty() ? head + "\"far\"}" : near(seg);
  }
  // The type of the value a LOAD or STORE moves: what its address points to. (The operator that stands for it may be the pointer's own
  // operation, `p->f` or `a[i]`: that one's result is the address.)
  std::string movedType(const Tree& t) {
    const PcodeOp* op = t.access;
    const Varnode* v = op->code() == CPUI_LOAD ? op->getOut() : op->getIn(2);
    const Datatype* at = op->getIn(1)->getHighTypeReadFacing(op);
    const Datatype* to = at->getMetatype() == TYPE_PTR ? static_cast<const TypePointer*>(at)->getPtrTo() : nullptr;
    if (to == nullptr || to->getSize() != v->getSize() || to->getMetatype() == TYPE_CODE)
      to = op->code() == CPUI_LOAD ? v->getHighTypeDefFacing() : v->getHighTypeReadFacing(op);
    return ",\"type\":" + type(to, highOf(v));
  }
  std::string farPointer(const Datatype* at) {
    const Datatype* to = static_cast<const TypePointer*>(at)->getPtrTo();
    if (to != nullptr && to->getMetatype() == TYPE_CODE)
      return "{\"kind\":\"fnptr\",\"space\":\"far\",\"fn\":{\"kind\":\"fn\",\"conv\":\"cdecl\",\"params\":[],\"result\":{\"at\":\"none\"}}}";
    return "{\"kind\":\"ptr\",\"space\":\"far\",\"to\":" + type(to) + "}";
  }
  // The same as the near pointer it is where only its offset is written, however wide the core has it.
  // `value`: what is read or written through it (null: neither). A four-byte pointer among those is a 32-bit offset where that value is one (KRNL386 keeps
  // its heap's in the stack), and a far one else (USER's 4:0B40).
  std::string nearPointer(const Datatype* at, const std::string& seg, const HighVariable* value = nullptr) {
    const Datatype* to = static_cast<const TypePointer*>(at)->getPtrTo();
    if (at->getSize() != 4 || (to != nullptr && to->getMetatype() == TYPE_CODE)) return l2Type(const_cast<Datatype*>(at), flat_, 0, false, seg);
    return "{\"kind\":\"ptr\",\"space\":\"near\",\"to\":" + l2Type(const_cast<Datatype*>(to), flat_, 1, value != nullptr && near32_->is(value)) + ",\"seg\":" + seg + "}";
  }
  std::string optype(const Tree& t) {
    if (t.op != nullptr && t.op->code() == CPUI_SEGMENTOP && !flat_) {   // (printed whole, MK_FP(segment, offset): a far pointer, however wide the core has it)
      const Datatype* at = t.op->getOut()->getHighTypeDefFacing();
      if (at->getMetatype() == TYPE_PTR) return ",\"type\":" + farPointer(at);
    }
    const Varnode* out = (t.op != nullptr) ? t.op->getOut() : nullptr;
    return (out != nullptr && out->getHigh() != nullptr) ? ",\"type\":" + type(out->getHighTypeDefFacing(), out->getHigh()) : "";
  }
  // The type of a piece of a variable (`x._2_2_`): the value's that is read or written there. What PrintC gives with the piece is the operation it is in, whose
  // result is something else: of `4 < x._2_2_` it is the comparison's, and the C compared a number without a sign as one with a sign (WINFILE's 8:093A).
  std::string pieceType(const Tree& t, const std::string& field) {
    int off = 0, size = 0, used = 0;
    if (std::sscanf(field.c_str(), "_%d_%d_%n", &off, &size, &used) != 2 || used != (int)field.size()) return optype(t);
    const Tree* leaf = &t;
    while (leaf->tok != nullptr && !leaf->kids.empty()) leaf = leaf->kids[0].get();
    const Varnode* v = leaf->tok == nullptr ? leaf->vn : nullptr;
    if (v == nullptr || v->isAnnotation() || v->getSize() != size || t.op == nullptr) return optype(t);
    if (v == t.op->getOut()) return ",\"type\":" + type(v->getHighTypeDefFacing(), v->getHigh());
    const int4 slot = t.op->getSlot(v);
    return slot < t.op->numInput() ? ",\"type\":" + type(v->getHighTypeReadFacing(t.op), v->getHigh()) : optype(t);
  }
  // ---- the same bits as a float and as a number
  // PrintC takes a value of a type not known for a float without a word: a stack slot of 8 bytes that is written whole as a double and read by halves is an
  // `xunknown8`, and `x = a / b` was in C the double made a whole number (the 3D savers printed their speed so, over the end of the text). Said as what it is:
  // a `bitcast` where a float meets a number.
  static bool isFloat(const Datatype* d) { return d != nullptr && d->getMetatype() == TYPE_FLOAT && (d->getSize() == 4 || d->getSize() == 8); }
  static bool isBits(const Datatype* d) {
    if (d == nullptr || (d->getSize() != 4 && d->getSize() != 8)) return false;
    const type_metatype m = d->getMetatype();
    return m == TYPE_INT || m == TYPE_UINT || m == TYPE_UNKNOWN;
  }
  // (a variable taken for a pointer that holds a float at times, `pfStack_8 = (float4 *)(a * b)`: C has no such cast, and the bits are what is meant. PINBALL
  // and OPENGL32 of Windows NT 4. A far pointer of 16-bit code has two parts, and is left.)
  bool isAddress(const Datatype* d) const { return flat_ && d != nullptr && d->getMetatype() == TYPE_PTR && (d->getSize() == 4 || d->getSize() == 8); }
  // (the type the C of `t` has, where that is certain)
  static const Datatype* valueType(const Tree& t) {
    if (t.tok == nullptr) {
      if (t.atype != vartoken || t.vn == nullptr || t.vn->isAnnotation()) return nullptr;
      if (t.vn->isConstant()) return readType(t.vn, t.op);
      try {   // (a variable's is what it is declared as, whatever this use of it is known to be)
        const HighVariable* h = t.vn->getHigh();
        const Symbol* s = h->getSymbol();
        if (s == nullptr) return h->getType();
        return s->getType() != nullptr && s->getType()->getSize() == t.vn->getSize() ? s->getType() : nullptr;
      } catch (LowlevelError&) { return nullptr; }
    }
    if (t.tok->type == OpToken::hiddenfunction) return t.kids.size() == 1 ? valueType(*t.kids[0]) : nullptr;
    if (t.tok->type == OpToken::presurround) return t.ct != nullptr ? t.ct : nullptr;
    const std::string& p = t.tok->print1;
    if (t.op == nullptr || p == "=" || p == "." || p == "->" || p == "[" || p == "&") return nullptr;
    if (t.tok->type == OpToken::unary_prefix && p == "*") {
      if (t.op->code() == CPUI_LOAD) return t.op->getOut()->getHighTypeDefFacing();
      if (t.op->code() != CPUI_STORE) return nullptr;
      const Datatype* at = t.op->getIn(1)->getHighTypeReadFacing(t.op);
      return at->getMetatype() == TYPE_PTR ? static_cast<const TypePointer*>(at)->getPtrTo() : nullptr;
    }
    return t.op->getOut() != nullptr ? t.op->getOut()->getHighTypeDefFacing() : nullptr;
  }
  std::string bitcast(const Datatype* to, const Tree& t, const OpToken* parent) {
    // (one already there is taken off: `(float8)CONCAT44(a, b)` kept as a number is the CONCAT44)
    if (t.tok != nullptr && t.tok->type == OpToken::presurround && t.op != nullptr && t.op->code() == CPUI_CAST && t.kids.size() == 1) {
      const Datatype* inner = valueType(*t.kids[0]);
      if (inner != nullptr && inner->getSize() == to->getSize() && (isBits(inner) && isBits(to))) return expr(*t.kids[0], parent);
    }
    return "{\"node\":\"Cast\",\"conv\":\"bitcast\",\"type\":" + type(to) + ",\"x\":" + expr(t, t.tok) + "}";
  }
  std::string addressOfBits(const Datatype* to, const std::string& bits) { return "{\"node\":\"Cast\",\"type\":" + type(to) + ",\"x\":" + bits + "}"; }
  const Datatype* baseType(int4 size, type_metatype m) const { return glb->types->getBase(size, m); }
  // what an operation takes of a value whose C is of the other kind
  std::string operand(const Tree& t, const PcodeOp* op, const OpToken* parent) {
    if (op == nullptr) return expr(t, parent);
    const Datatype* d = valueType(t);
    switch (op->code()) {
    case CPUI_FLOAT_ADD: case CPUI_FLOAT_SUB: case CPUI_FLOAT_MULT: case CPUI_FLOAT_DIV: case CPUI_FLOAT_EQUAL: case CPUI_FLOAT_NOTEQUAL:
    case CPUI_FLOAT_LESS: case CPUI_FLOAT_LESSEQUAL: case CPUI_FLOAT_NEG: case CPUI_FLOAT_ABS: case CPUI_FLOAT_SQRT: case CPUI_FLOAT_NAN:
    case CPUI_FLOAT_FLOAT2FLOAT: case CPUI_FLOAT_TRUNC: case CPUI_FLOAT_CEIL: case CPUI_FLOAT_FLOOR: case CPUI_FLOAT_ROUND:
      if (isBits(d) || isAddress(d)) return bitcast(baseType(d->getSize(), TYPE_FLOAT), t, parent);
      break;
    case CPUI_SUBPIECE: case CPUI_PIECE:
      if (isFloat(d)) return bitcast(baseType(d->getSize(), TYPE_UINT), t, parent);
      break;
    // (a whole number in a variable that is a float elsewhere: `a1 + fVar3 * 4` counts with its bits. SSPIPES of Windows NT 4)
    case CPUI_INT_ADD: case CPUI_INT_SUB: case CPUI_INT_MULT: case CPUI_INT_LEFT: case CPUI_INT_RIGHT: case CPUI_INT_SRIGHT: case CPUI_INT_AND: case CPUI_INT_OR:
    case CPUI_INT_XOR: case CPUI_INT_NEGATE: case CPUI_INT_2COMP:
      if (flat_ && isFloat(d)) return bitcast(baseType(d->getSize(), TYPE_INT), t, parent);
      break;
    // (`fild` of a variable taken for a pointer: C makes a float of a number only. OPENGL32)
    case CPUI_FLOAT_INT2FLOAT:
      if (isAddress(d)) return addressOfBits(baseType(d->getSize(), TYPE_INT), expr(t, parent));
      break;
    default: break;
    }
    return expr(t, parent);
  }
  std::string expr(const Tree& t, const OpToken* parent = nullptr) {
    if (t.tok == nullptr) return leaf(t);
    const OpToken& k = *t.tok;
    auto kid = [&](size_t i) { return i < t.kids.size() ? expr(*t.kids[i], &k) : unsupported("missing", k.print1); };
    auto taken = [&](size_t i) { return i < t.kids.size() ? operand(*t.kids[i], t.op, &k) : unsupported("missing", k.print1); };
    switch (k.type) {
    case OpToken::binary: {
      const std::string& p = k.print1;
      if (p == "=" && t.kids.size() == 2) {
        const Datatype *to = valueType(*t.kids[0]), *from = valueType(*t.kids[1]);
        if (to != nullptr && from != nullptr && to->getSize() == from->getSize() && ((isBits(to) && isFloat(from)) || (isFloat(to) && (isBits(from) || isAddress(from)))))
          return "{\"node\":\"Assign\",\"target\":" + kid(0) + ",\"value\":" + bitcast(to, *t.kids[1], &k) + "}";
        if (from != nullptr && isAddress(to) && isFloat(from) && to->getSize() == from->getSize())
          return "{\"node\":\"Assign\",\"target\":" + kid(0) + ",\"value\":" + addressOfBits(to, bitcast(baseType(to->getSize(), TYPE_UINT), *t.kids[1], &k)) + "}";
      }
      if (p == "=")
        return "{\"node\":\"Assign\",\"target\":" + kid(0) + ",\"value\":" + kid(1) + "}";
      if (p.size() >= 2 && p.back() == '=' && p != "==" && p != "!=" && p != "<=" && p != ">=")
        return "{\"node\":\"Assign\",\"op\":" + jsonText(p.substr(0, p.size() - 1)) + ",\"target\":" + kid(0) +
               ",\"value\":" + kid(1) + "}";
      if (p == "::") return kid(1);                          // a scope's name before a symbol's: the symbol
      if (p == "." || p == "->") {
        std::string field = t.kids.size() > 1 ? t.kids[1]->name : "";
        std::string obj = p == "->" ? "{\"node\":\"Unary\",\"op\":\"*\",\"x\":" + kid(0) + "}" : kid(0);
        return "{\"node\":\"Select\"" + accessed(t) + (t.access != nullptr ? movedType(t) : pieceType(t, field)) + ",\"obj\":" + obj + ",\"sym\":" + sym("field", field) + "}";
      }
      return "{\"node\":\"Binary\"" + optype(t) + ",\"op\":" + jsonText(p) + ",\"left\":" + taken(0) +
             ",\"right\":" + taken(1) + "}";
    }
    case OpToken::unary_prefix:
      return "{\"node\":\"Unary\"" + accessed(t) + (t.access != nullptr && t.access->code() == CPUI_STORE ? movedType(t) : optype(t)) + ",\"op\":" + jsonText(k.print1) + ",\"x\":" + taken(0) + "}";
    case OpToken::postsurround:
      if (k.print1 == "(") {                                  // a call: the function, then its arguments
        std::vector<std::string> a;
        if (t.kids.size() > 1) args(*t.kids[1], a, &k, t.op);
        std::string list;
        for (auto& s : a) list += (list.empty() ? "" : ",") + s;
        return "{\"node\":\"Call\"" + optype(t) + ",\"target\":" + (registerCall(t.op).empty() ? kid(0) : asMethod(kid(0), registerCall(t.op))) + ",\"args\":[" + list + "]}";
      }
      if (k.print1 == "[")
        return "{\"node\":\"Index\"" + accessed(t) + (t.access != nullptr ? movedType(t) : optype(t)) + ",\"arr\":" + kid(0) + ",\"index\":" + kid(1) + "}";
      break;
    case OpToken::presurround:
      if (k.print1 == "(" && !t.kids.empty() && (t.ct != nullptr || (t.op != nullptr && t.op->getOut() != nullptr))) {
        // (a CAST op between a float and a number of the same size reads the same bytes as the other type; a value
        // conversion is the INT2FLOAT / TRUNC op, a different one: the back ends write this one as a reinterpretation)
        std::string conv;
        if (t.op != nullptr && t.op->code() == CPUI_CAST && t.op->getOut() != nullptr && t.op->numInput() == 1) {
          const Datatype* to = t.ct ? t.ct : t.op->getOut()->getHighTypeDefFacing();
          const Datatype* from = t.op->getIn(0)->getHighTypeReadFacing(t.op);
          const auto number = [](const Datatype* d) {
            const type_metatype m = d->getMetatype();
            return m == TYPE_INT || m == TYPE_UINT || m == TYPE_UNKNOWN;
          };
          if (to->getSize() == from->getSize() && (to->getSize() == 4 || to->getSize() == 8) &&
              ((to->getMetatype() == TYPE_FLOAT && (number(from) || isAddress(from) || (flat_ && from->getMetatype() == TYPE_STRUCT))) || (from->getMetatype() == TYPE_FLOAT && number(to))))
            conv = ",\"conv\":\"bitcast\"";
          if (isAddress(to) && isFloat(from) && to->getSize() == from->getSize()) return addressOfBits(to, bitcast(baseType(to->getSize(), TYPE_UINT), *t.kids.back(), &k));
        }
        if (!flat_ && t.op != nullptr && t.op->code() == CPUI_SEGMENTOP && t.ct != nullptr && t.ct->getMetatype() == TYPE_PTR) {
          // `(int2 *)MK_FP(s, o)`, or the cast of the offset alone, `(int2 *)0x298`: near, in the segment of the address
          const bool whole = t.kids.back()->tok != nullptr && t.kids.back()->tok->print1 == "(" && t.kids.back()->op == t.op;
          const std::string seg = segmentText(t.op->getIn(1));
          return "{\"node\":\"Cast\",\"type\":" + (whole ? farPointer(t.ct) : nearPointer(t.ct, seg.empty() ? "\"unknown\"" : seg, movedHigh(t.op))) +
                 ",\"x\":" + operand(*t.kids.back(), t.op, &k) + "}";
        }
        if (const std::string seg = castSegment(t); !seg.empty())
          return "{\"node\":\"Cast\",\"type\":" + nearPointer(castType(t), seg, movedHigh(t.op)) + ",\"x\":" + operand(*t.kids.back(), t.op, &k) + "}";
        return "{\"node\":\"Cast\"" + conv + ",\"type\":" + type(t.ct ? t.ct : t.op->getOut()->getHighTypeDefFacing(), t.op != nullptr && t.op->getOut() != nullptr ? highOf(t.op->getOut()) : nullptr) +
               ",\"x\":" + operand(*t.kids.back(), t.op, &k) + "}";      // a cast: (type) x
      }
      break;
    case OpToken::hiddenfunction:
      if (t.kids.size() == 1)                                 // nothing printed: what it applies to,
        return hiddenBrackets(parent, *t.kids[0])             // in the brackets PrintC gives it there
            ? "{\"node\":\"Paren\",\"x\":" + expr(*t.kids[0], &k) + "}" : expr(*t.kids[0], &k);
      break;
    case OpToken::space:
      if (t.kids.size() == 1) return kid(0);
      break;
    }
    return unsupported("operator", k.print1 + k.print2);
  }
  // the instructions an expression was made from: every operator's and leaf's p-code op's address
  static void addresses(const Tree& t, std::set<uintb>& at) {
    // (an operator's op, a variable leaf's: other atoms do not say an op of their own)
    bool has = t.op != nullptr && (t.tok != nullptr || t.atype == vartoken);
    const AddrSpace* sp = has ? t.op->getAddr().getSpace() : nullptr;
    if (sp != nullptr && sp->getType() == IPTR_PROCESSOR)   // (an instruction's: not a constant's, a temporary's)
      at.insert(t.op->getAddr().getOffset());
    for (auto& k : t.kids) addresses(*k, at);
  }
  // L2's "at" (docs/design/l2.md section 8, provenance): the addresses, in order
  static std::string atJson(const std::set<uintb>& at) {
    std::string s;
    for (uintb a : at) s += (s.empty() ? "" : ",") + std::to_string((unsigned long long)a);
    return "[" + s + "]";
  }
  // a statement's origin, `,"origin":{"at":[...]}` -- none where no instruction made it (a break the
  // structure adds after a case, the loop of a `do { } while (true)`)
  static std::string origin(const std::set<uintb>& at) {
    return at.empty() ? "" : ",\"origin\":{\"at\":" + atJson(at) + "}";
  }
  // the address of an op of the code (not of a constant or a temporary), into `at`
  static void opAt(const PcodeOp* op, std::set<uintb>& at) {
    const AddrSpace* sp = op != nullptr ? op->getAddr().getSpace() : nullptr;
    if (sp != nullptr && sp->getType() == IPTR_PROCESSOR) at.insert(op->getAddr().getOffset());
  }
  // where a block begins (its first basic block's entry), as the origin of a label or a case
  static std::set<uintb> entryAt(const FlowBlock* bl) {
    std::set<uintb> at;
    bl = bl != nullptr ? bl->getFrontLeaf() : nullptr;
    if (bl == nullptr) return at;
    const FlowBlock* b = bl->getType() == FlowBlock::t_copy ? bl->subBlock(0) : bl;
    if (b != nullptr && b->getType() == FlowBlock::t_basic) {
      Address a = ((const BlockBasic*)b)->getEntryAddr();
      if (a.getSpace() != nullptr && a.getSpace()->getType() == IPTR_PROCESSOR) at.insert(a.getOffset());
    }
    return at;
  }
  std::set<uintb> captured_;                        // what the last capture's expressions came from
  std::vector<std::set<uintb>> capturedEach_;       // ... each of them
  // the expressions PrintC placed while `f` ran
  std::vector<std::string> capture(const std::function<void()>& f) {
    // (an operator still waiting for operands from before -- placed where no expression was being
    // captured -- would take this expression's parts as its own, and the statement would be
    // empty: the case labels' casts did so, and `return x + 1` came out `return`. Never silently:
    // the expression is said to be unfinished, and the back end declines the function)
    bool dangling = !stack_.empty();
    stack_.clear();
    open_.reset();
    size_t before = done_.size();
    f();
    dangling = dangling || !stack_.empty();
    stack_.clear();
    std::vector<std::string> out;
    if (dangling) {
      done_.resize(before);
      captured_.clear();
      capturedEach_.assign(1, {});
      out.push_back(unsupported("unfinished", ""));
      return out;
    }
    captured_.clear();
    capturedEach_.clear();
    for (size_t i = before; i < done_.size(); ++i) {
      out.push_back(expr(*done_[i]));
      capturedEach_.emplace_back();
      addresses(*done_[i], capturedEach_.back());
      captured_.insert(capturedEach_.back().begin(), capturedEach_.back().end());
    }
    done_.resize(before);
    return out;
  }

  // ------------------------------------------------------------------------------- statements
  std::string label(const FlowBlock* bl) {                    // PrintC::emitLabel, as a name
    bl = bl->getFrontLeaf();
    if (bl == nullptr) return "";
    const BlockBasic* bb = (const BlockBasic*)bl->subBlock(0);
    Address addr = bb->getEntryAddr();
    if (!bb->hasSpecialLabel() && bb->getType() == FlowBlock::t_basic) {
      Symbol* s = bb->getFuncdata()->getScopeLocal()->queryCodeLabel(addr);
      if (s != nullptr) return s->getDisplayName();
    }
    std::ostringstream lb;
    lb << (bb->isJoined() ? "joined_" : bb->isDuplicated() ? "dup_" : "code_") << addr.getShortcut();
    addr.printRaw(lb);
    if (bb->getType() == FlowBlock::t_basic) {   // (the copies of a region begin at one address, and a function has one label of a name: as PrintC::emitLabel's)
        const BlockGraph& blocks = static_cast<const BlockBasic*>(bb)->getFuncdata()->getBasicBlocks();
        int before = 0;
        for (int4 n = 0; n < blocks.getSize(); ++n) {
            const BlockBasic* other = static_cast<const BlockBasic*>(blocks.getBlock(n));
            if (other == bb) break;
            if (other->isJoined() == bb->isJoined() && other->isDuplicated() == bb->isDuplicated() && other->getEntryAddr() == addr) ++before;
        }
        if (before != 0) lb << '_' << std::dec << before;
    }
    return lb.str();
  }
  void add(const std::string& stmt) { lists_.back().push_back({stmt, "", false}); }
  void addLabel(const FlowBlock* bl) {                        // PrintC::emitLabelStatement
    if (isSet(only_branch) || !bl->isUnstructuredTarget() || bl->getType() != FlowBlock::t_copy) return;
    add("{\"node\":\"Labeled\"" + origin(entryAt(bl)) + ",\"label\":" + jsonText(label(bl)) + ",\"body\":[]}");
  }
  void addAnyLabel(const FlowBlock* bl) {
    if (bl->isLabelBumpUp()) return;
    bl = bl->getFrontLeaf();
    if (bl != nullptr) addLabel(bl);
  }
  // (`op`: the branch instruction the jump is, where there is one -- its origin)
  std::string jump(const FlowBlock* target, uint4 type, const PcodeOp* op = nullptr) {
    std::set<uintb> at;
    if (op != nullptr && op->isBranch()) opAt(op, at);
    if (type == FlowBlock::f_break_goto) return "{\"node\":\"Break\"" + origin(at) + "}";
    if (type == FlowBlock::f_continue_goto) return "{\"node\":\"Continue\"" + origin(at) + "}";
    return "{\"node\":\"Goto\"" + origin(at) + ",\"label\":" + jsonText(target ? label(target) : "") + "}";
  }
  // the statements `bl` prints with these modes
  std::vector<Item> collect(const FlowBlock* bl, uint4 on, uint4 off = 0) {
    pushMod();
    unsetMod(off);
    setMod(on);
    lists_.emplace_back();
    bl->emit(this);
    std::vector<Item> got = std::move(lists_.back());
    lists_.pop_back();
    popMod();
    return got;
  }
  static std::string array(const std::vector<Item>& items) {
    std::string s;
    for (auto& i : items)
      s += (s.empty() ? "" : ",") + (i.cond ? "{\"node\":\"ExprStmt\",\"expr\":" + i.expr + ",\"origin\":{\"at\":" +
                                     atJson(i.at) + "}}" : i.stmt);
    return "[" + s + "]";
  }
  std::set<uintb> conditionAt_;                     // what the last condition() was made from
  // one expression of what `bl` prints as a condition: statements in it joined by the comma operator
  std::string condition(const FlowBlock* bl, uint4 on, uint4 off = 0) {
    std::vector<Item> got = collect(bl, on, off);
    std::string e;
    conditionAt_.clear();
    for (auto& i : got) conditionAt_.insert(i.at.begin(), i.at.end());
    for (auto& i : got) {
      // (a comment the core sorted into a loop's comma list has no statement to stand beside: L2
      // cannot say where PrintC writes it, so the back end keeps the printed C)
      std::string x = i.comment ? unsupported("comment", i.stmt) : i.expr.empty() ? unsupported("statement", "") : i.expr;
      e = e.empty() ? x : "{\"node\":\"Binary\",\"op\":\",\",\"left\":" + e + ",\"right\":" + x + "}";
    }
    return e.empty() ? unsupported("condition", "") : e;
  }

  void emitBlockBasic(const BlockBasic* bb) override {
    commsorter.setupBlockList(bb);
    addLabel(bb);
    if (isSet(only_branch)) {
      const PcodeOp* inst = bb->lastOp();
      if (inst != nullptr && inst->isBranch())
        for (auto& e : capture([&] { emitExpression(inst); })) {
          lists_.back().push_back({"", e, true, captured_});
          lists_.back().back().at.insert(inst->getAddr().getOffset());
        }
      return;
    }
    for (auto it = bb->beginOp(); it != bb->endOp(); ++it) {
      const PcodeOp* inst = *it;
      if (inst->notPrinted()) continue;
      if (inst->isBranch() && (isSet(no_branch) || inst->code() == CPUI_BRANCH)) continue;
      const Varnode* vn = inst->getOut();
      if (vn != nullptr && vn->isImplied()) continue;
      if (!isSet(comma_separate)) emitCommentGroup(inst);     // (the comments before it, as PrintC)
      statement(inst);
    }
    emitCommentGroup(nullptr);                                // (and any left in the block)
  }
  // the comments PrintC writes for a condition's blocks before the statement that tests it
  // (emitCommentBlockTree), as Comment statements
  std::vector<Item> comments(const FlowBlock* bl) {
    lists_.emplace_back();
    emitCommentBlockTree(bl);
    std::vector<Item> got = std::move(lists_.back());
    lists_.pop_back();
    return got;
  }
  void statement(const PcodeOp* inst) {
    std::vector<std::string> e = capture([&] { emitExpression(inst); });
    std::string x = e.empty() ? "" : e.back();
    std::set<uintb> at = captured_;
    at.insert(inst->getAddr().getOffset());
    if (inst->code() == CPUI_CBRANCH || inst->code() == CPUI_BRANCHIND) {
      lists_.back().push_back({"", x.empty() ? unsupported("condition", "") : x, true, at});
      return;
    }
    if (inst->code() == CPUI_RETURN && inst->getHaltType() == 0) {
      lists_.back().push_back({"{\"node\":\"Return\"" + (x.empty() ? "" : ",\"expr\":" + x) + ",\"origin\":{\"at\":" + atJson(at) + "}}",
                               x, false, at});
      return;
    }
    if (x.empty()) x = unsupported("statement", get_opname(inst->code()));
    lists_.back().push_back({"{\"node\":\"ExprStmt\",\"expr\":" + x + ",\"origin\":{\"at\":" + atJson(at) + "}}", x, false, at});
  }
  void emitBlockGraph(const BlockGraph* bl) override {
    for (FlowBlock* b : bl->getList()) b->emit(this);
  }
  void emitBlockCopy(const BlockCopy* bl) override {
    addAnyLabel(bl);
    bl->subBlock(0)->emit(this);
  }
  void emitBlockGoto(const BlockGoto* bl) override {
    for (auto& i : collect(bl->getBlock(0), no_branch)) lists_.back().push_back(i);
    if (bl->gotoPrints()) add(jump(bl->getGotoTarget(), bl->getGotoType(), bl->getBlock(0)->lastOp()));
  }
  void emitBlockLs(const BlockList* bl) override {
    if (isSet(only_branch)) {
      bl->getBlock(bl->getSize() - 1)->emit(this);
      return;
    }
    int n = bl->getSize();
    if (n == 0) return;
    pushMod();
    setMod(no_branch);
    for (int i = 0; i < n - 1; ++i) bl->getBlock(i)->emit(this);
    popMod();
    bl->getBlock(n - 1)->emit(this);                         // the last keeps the caller's modes
  }
  std::vector<const Symbol*> declared_;             // the locals emitLocalVarDecls named
  void emitVarDeclStatement(const Symbol* sym) override { declared_.push_back(sym); }
  void emitBlockCondition(const BlockCondition* bl) override {
    if (isSet(no_branch)) {
      bl->getBlock(0)->emit(this);
      return;
    }
    if (isSet(only_branch) || isSet(comma_separate)) {
      std::string a = condition(bl->getBlock(0), 0);
      std::set<uintb> at = conditionAt_;
      std::string b = condition(bl->getBlock(1), comma_separate, only_branch);
      at.insert(conditionAt_.begin(), conditionAt_.end());
      std::string op = bl->getOpcode() == CPUI_BOOL_AND ? "&&" : "||";
      // PrintC brackets both sides of a condition joined by the structure (emitBlockCondition):
      // `(a) && (b)`, where an && inside one expression is printed bare
      lists_.back().push_back({"", "{\"node\":\"Binary\",\"op\":\"" + op + "\",\"left\":{\"node\":\"Paren\",\"x\":" + a +
                                   "},\"right\":{\"node\":\"Paren\",\"x\":" + b + "}}", true, at});
    }
  }
  void emitBlockIf(const BlockIf* bl) override {
    pushMod();
    unsetMod(no_branch | only_branch | pending_brace);
    const FlowBlock* cb = bl->getBlock(0);
    for (auto& i : collect(cb, no_branch)) lists_.back().push_back(i);
    for (auto& i : comments(cb)) lists_.back().push_back(i);
    std::string cond = condition(cb, only_branch);
    FlowBlock::block_type t = bl->getType();
    std::string s = "{\"node\":\"If\",\"origin\":{\"at\":" + atJson(conditionAt_) + "},\"cond\":" + cond + ",\"then\":";
    std::vector<Item> after;
    if (t == FlowBlock::t_ifgoto) {
      const BlockIfGoto* g = (const BlockIfGoto*)bl;
      s += jump(g->getGotoTarget(), g->getGotoType(), cb->lastOp());   // one statement, not a block: PrintC
                                                             // writes it braceless, `if (c) goto x;`
    }
    else {
      s += array(collect(bl->getBlock(1), no_branch));
      if (t == FlowBlock::t_ifelse) {
        // PrintC merges `else` and `if` only where the else-part IS an if; one that only holds an
        // if keeps its braces -- as a Block here, so the C back end can tell them apart
        FlowBlock::block_type et = bl->getBlock(2)->getType();
        std::string e = array(collect(bl->getBlock(2), no_branch));
        bool merges = et == FlowBlock::t_if || et == FlowBlock::t_ifelse || et == FlowBlock::t_ifgoto;
        s += ",\"orelse\":" + (merges ? e : "[{\"node\":\"Block\",\"stmts\":" + e + "}]");
      }
      else if (t == FlowBlock::t_ifnoexit) after = collect(bl->getBlock(2), no_branch);
    }
    add(s + "}");
    for (auto& i : after) lists_.back().push_back(i);
    popMod();
  }
  void emitBlockWhileDo(const BlockWhileDo* bl) override {
    pushMod();
    unsetMod(no_branch | only_branch);
    addAnyLabel(bl);
    const FlowBlock* cb = bl->getBlock(0);
    if (bl->getIterateOp() != nullptr) {                      // PrintC::emitForLoop
      for (auto& i : comments(cb)) lists_.back().push_back(i);
      std::string init, step;
      // (each part's origin: the instructions of its expression and the op it is, as a statement's)
      auto parts = [&](const PcodeOp* op, std::string& into) {
        std::vector<std::string> got = capture([&] { pushMod(); setMod(comma_separate); emitExpression(op); popMod(); });
        for (size_t i = 0; i < got.size(); ++i) {
          std::set<uintb> at = capturedEach_[i];
          opAt(op, at);
          into += (into.empty() ? "" : ",") + ("{\"node\":\"ExprStmt\",\"expr\":" + got[i] + origin(at) + "}");
        }
      };
      if (const PcodeOp* op = bl->getInitializeOp()) parts(op, init);
      std::string cond = condition(cb, comma_separate);
      std::set<uintb> condAt = conditionAt_;
      parts(bl->getIterateOp(), step);
      add("{\"node\":\"For\"" + origin(condAt) + ",\"init\":[" + init + "],\"cond\":" + cond + ",\"update\":[" + step +
          "],\"body\":" + array(collect(bl->getBlock(1), no_branch)) + "}");
    }
    else if (bl->hasOverflowSyntax()) {                       // while (true) { cond's statements; if (c) break; ...
      std::vector<Item> body = collect(cb, no_branch);
      for (auto& i : comments(cb)) body.push_back(i);
      std::string test = condition(cb, only_branch);
      std::set<uintb> condAt = conditionAt_, br;
      opAt(cb->lastOp(), br);
      body.push_back({"{\"node\":\"If\"" + origin(condAt) + ",\"cond\":" + test + ",\"then\":{\"node\":\"Break\"" +
                      origin(br) + "}}", "", false});   // (braceless)
      for (auto& i : collect(bl->getBlock(1), no_branch)) body.push_back(i);
      add("{\"node\":\"While\"" + origin(condAt) + ",\"cond\":{\"node\":\"Lit\",\"type\":{\"kind\":\"bool\"},\"value\":true},\"body\":" +
          array(body) + "}");
    }
    else {
      for (auto& i : comments(cb)) lists_.back().push_back(i);
      std::string cond = condition(cb, comma_separate);
      std::set<uintb> condAt = conditionAt_;
      add("{\"node\":\"While\"" + origin(condAt) + ",\"cond\":" + cond + ",\"body\":" +
          array(collect(bl->getBlock(1), no_branch)) + "}");
    }
    popMod();
  }
  void emitBlockDoWhile(const BlockDoWhile* bl) override {
    pushMod();
    unsetMod(no_branch | only_branch);
    addAnyLabel(bl);
    std::string body = array(collect(bl->getBlock(0), no_branch));
    std::string cond = condition(bl->getBlock(0), only_branch);
    add("{\"node\":\"DoWhile\"" + origin(conditionAt_) + ",\"body\":" + body + ",\"cond\":" + cond + "}");
    popMod();
  }
  void emitBlockInfLoop(const BlockInfLoop* bl) override {
    pushMod();
    unsetMod(no_branch | only_branch);
    addAnyLabel(bl);
    add("{\"node\":\"DoWhile\",\"body\":" + array(collect(bl->getBlock(0), 0)) +
        ",\"cond\":{\"node\":\"Lit\",\"type\":{\"kind\":\"bool\"},\"value\":true}}");
    popMod();
  }
  void emitBlockSwitch(const BlockSwitch* bl) override {
    pushMod();
    unsetMod(no_branch | only_branch);
    for (auto& i : collect(bl->getSwitchBlock(), no_branch)) lists_.back().push_back(i);
    std::string sel = condition(bl->getSwitchBlock(), only_branch | comma_separate);
    std::set<uintb> selAt = conditionAt_;
    const Datatype* ct = bl->getSwitchType();
    std::string cases;
    int n = bl->getNumCaseBlocks();
    for (int i = 0; i < n; ++i) {
      std::string labels;
      if (!bl->isDefaultCase(i))
        for (int j = 0; j < bl->getNumLabels(i); ++j) {
          uintb v = bl->getLabel(i, j);
          int bits = 8 * (int)ct->getSize();
          std::string value = (ct->getMetatype() == TYPE_INT && bits < 64 && ((v >> (bits - 1)) & 1))
              ? std::to_string((long long)v - (1ll << bits)) : std::to_string((unsigned long long)v);
          // and as PrintC::emitSwitchCase spells it (`'\"'`, a hexadecimal one)
          std::string text;
          uint4 format = bl->getDisplayFormat() != 0 ? bl->getDisplayFormat() : ct->getDisplayFormat();
          spell_ = &text;
          spellOps_.clear();
          spellCast_ = nullptr;
          pushConstant(v, ct, casetoken, nullptr, bl->getCaseBlock(i)->firstOp(), format);
          recurse();
          spell_ = nullptr;
          std::string lab = "{\"node\":\"Lit\",\"type\":" + type(ct) + ",\"value\":" + value +
                            (text.empty() ? "" : ",\"text\":" + jsonText(text)) + "}";
          // and the cast PrintC writes before it, where it writes one (a switch on a pointer)
          for (auto it = spellOps_.rbegin(); it != spellOps_.rend(); ++it) {
            const Tree& o = **it;
            if (o.tok->type == OpToken::presurround && o.tok->print1 == "(" && o.ct != nullptr)
              lab = "{\"node\":\"Cast\",\"type\":" + type(o.ct) + ",\"x\":" + lab + "}";
            else if (o.tok->type == OpToken::hiddenfunction || o.tok->type == OpToken::space)
              continue;                                       // (nothing printed: as expr() reads one)
            else
              lab = unsupported("case label", o.tok->print1 + o.tok->print2);
          }
          spellOps_.clear();
          labels += (labels.empty() ? "" : ",") + lab;
        }
      std::vector<Item> body;
      if (bl->getGotoType(i) != 0) body.push_back({jump(bl->getCaseBlock(i), bl->getGotoType(i)), "", false});
      else {
        body = collect(bl->getCaseBlock(i), 0);
        if (bl->isExit(i) && i != n - 1) body.push_back({"{\"node\":\"Break\"}", "", false});
      }
      cases += (cases.empty() ? "" : ",") + ("{\"node\":\"Case\"" + origin(entryAt(bl->getCaseBlock(i))) +
               ",\"labels\":[" + labels + "],\"default\":" +
               (bl->isDefaultCase(i) ? "true" : "false") + ",\"body\":" + array(body) + "}");
    }
    add("{\"node\":\"Switch\"" + origin(selAt) + ",\"expr\":" + sel + ",\"cases\":[" + cases + "]}");
    popMod();
  }

  // the body: the locals, then the statements
  std::string body(Funcdata* fd) {
    lists_.clear();
    header_.clear();
    // the comments, sorted to their places as PrintC::docFunction sorts them; the header's first
    commsorter.setupFunctionList(instr_comment_type | head_comment_type, fd, *fd->getArch()->commentdb, option_unplaced);
    emitCommentFuncHeader(fd);
    lists_.emplace_back();
    pushScope(fd->getScopeLocal());                          // (names as seen from inside: no `f::x`)
    const BlockGraph& g = fd->getStructure();
    if (g.getSize() != 0) g.emit(this);
    else emitBlockGraph(&fd->getBasicBlocks());              // (not structured: the blocks in order)
    // the locals PrintC declares, in its order: its own walk of the scopes, each declaration
    // caught (emitVarDeclStatement, below) instead of printed
    declared_.clear();
    emitLocalVarDecls(fd);
    std::string locals;
    std::set<std::string> said;
    for (const Symbol* s : declared_) {
      if (s->getType() == nullptr || !said.insert(s->getDisplayName()).second) continue;
      // and, with CB_FRAME16=1, where the original keeps it: its stack place, a register (the frame
      // pass lays a 16-bit source's locals out by these, decompile/frame16.py)
      std::string at;
      if (g_frame16) {
        const MapEntry* me = dynamic_cast<const MapEntry*>(const_cast<Symbol*>(s)->getFirstWholeMap());
        if (me != nullptr) at = ",\"at\":" + l2Location(*glb, me->getAddr(), me->getSize());   // (a dynamic entry has no storage of its own)
      }
      locals += (locals.empty() ? "" : ",") + ("{\"node\":\"Local\",\"sym\":" + sym("local", s->getDisplayName()) +
                ",\"type\":" + l2Type(s->getType(), flat_, 0, near32_->declared(symbolHighs(fd, s)),
                                          s->getType()->getMetatype() == TYPE_PTR && s->getType()->getSize() == 2 ? segment(symbolHighs(fd, s)) : "\"ds\"") + at + "}");
    }
    std::string stmts = array(lists_.back());
    lists_.clear();
    popScope();
    clear();
    return "[" + locals + (locals.empty() || stmts == "[]" ? "" : ",") + stmts.substr(1);
  }
};

// The function as L2: its declaration (l2Function), its parameters and its body.
std::string l2Document(Architecture& m, Funcdata* fd, bool flat, int* unsupported) {
  const Near32 near32(m, fd, flat);
  PrintL2 l2(&m, flat, near32);
  l2.findSegments(fd);
  const auto segment = [&](const std::vector<const HighVariable*>& parts) { return l2.segment(parts); };
  std::string decl = l2Function(m, fd, flat, near32, segment);
  std::string params;
  const FuncProto& p = fd->getFuncProto();
  for (int i = 0; i < p.numParams(); ++i) {
    ProtoParameter* q = p.getParam(i);
    params += (params.empty() ? "" : ",") + ("{\"node\":\"Param\",\"sym\":{\"kind\":\"param\",\"name\":" +
              jsonText(q->getName()) + "},\"type\":" + l2Type(q->getType(), flat, 0, near32.declared(parameterHighs(fd, i)), segment(parameterHighs(fd, i, 2))) + "}");
  }
  std::string body, comments;
  try {
    body = l2.body(fd);
    if (unsupported) *unsupported = l2.unsupported();
    for (const std::string& c : l2.header()) comments += (comments.empty() ? "" : ",") + c;
  } catch (LowlevelError& e) {
    body = "[{\"node\":\"Unsupported\",\"kind\":\"body\",\"raw\":" + jsonText(e.explain) + "}]";
    if (unsupported) *unsupported = 1;
  }
  decl.pop_back();                                            // (the closing brace: more fields)
  // the comments PrintC writes above the function (its warnings), each as the core wrote it
  if (!comments.empty()) decl += ",\"comments\":[" + comments + "]";
  return decl + ",\"params\":[" + params + "],\"body\":" + body + "}";
}

struct FieldUse { int size; Datatype* type; };

// A function's prototype as the description set it, to put back once the function is written
struct ProtoSnap {
  PrototypePieces pieces;
  bool in_lock = false, out_lock = false, model_lock = false;
  int4 pop = 0;
  // (a prototype in storage of its own -- __regs: EDI, then the stack -- keeps it: setPieces places the parameters as the model
  // would, the first on the stack, and the register's name went to the stack's first word while the register was left unset)
  std::vector<ParameterPieces> custom;
};

ProtoSnap snapProto(Machine& m, FuncProto& fp, const std::string& name) {
  ProtoSnap s;
  s.pieces.model = m.getModel(fp.getModelName());
  s.pieces.name = name;
  s.pieces.outtype = fp.getOutputType();
  s.pieces.firstVarArgSlot = fp.isDotdotdot() ? fp.numParams() : -1;
  for (int4 i = 0; i < fp.numParams(); ++i) {
    s.pieces.intypes.push_back(fp.getParam(i)->getType());
    s.pieces.innames.push_back(fp.getParam(i)->getName());
  }
  if (fp.hasCustomStorage())
    for (int4 i = 0; i < fp.numParams(); ++i) {
      ParameterPieces p;
      p.addr = fp.getParam(i)->getAddress();
      p.type = fp.getParam(i)->getType();
      p.flags = 0;
      s.custom.push_back(p);
    }
  s.in_lock = fp.isInputLocked();
  s.out_lock = fp.isOutputLocked();
  s.model_lock = fp.isModelLocked();
  s.pop = fp.getExtraPop();
  return s;
}

void restoreProto(FuncProto& fp, const ProtoSnap& s) {
  // (unlocked too: what the analysis committed -- its parameters, its result -- would be what the
  // next function to call it starts from, so the C of a function would depend on which functions
  // the same analysis wrote before it)
  fp.setPieces(s.pieces);
  if (!s.custom.empty()) fp.setCustomInputs(s.custom, s.pieces.innames);
  fp.setExtraPop(s.pop);
  fp.setInputLock(s.in_lock);                    // (unlocked: the analysis's parameters go with it)
  fp.setOutputLock(s.out_lock);
  fp.setModelLock(s.model_lock);
}
struct Sketch {
  std::map<int64_t, FieldUse> fields;
  bool bad = false;
  bool isFar = false;                                // (16-bit: reached as a far pointer)
  bool farSeen = false;                              // (16-bit: used as a far pointer at all)
  bool mixed = false;                                // (near and far both)
};

// The high-level variable a varnode belongs to, or null (an annotation has none)
HighVariable* highOf(Varnode* vn) {
  return vn->hasHigh() ? vn->getHigh() : nullptr;
}

// The variable an address is `base + offset` of, through constant additions
bool baseOf(Varnode* vn, Varnode*& base, int64_t& off) {
  off = 0;
  for (int depth = 0; depth < 16; ++depth) {
    if (vn->isConstant() || vn->isSpacebase() || vn->isAnnotation()) return false;
    PcodeOp* def = vn->isWritten() ? vn->getDef() : nullptr;
    if (def != nullptr) {
      const OpCode oc = def->code();
      if ((oc == CPUI_INT_ADD || oc == CPUI_PTRSUB) && def->getIn(1)->isConstant()) {
        const Varnode* c = def->getIn(1);
        off += sign_extend(c->getOffset(), c->getSize() * 8 - 1);
        vn = def->getIn(0);
        continue;
      }
      // a copy is the same pointer: the constraint belongs to what it was copied from (a
      // parameter moved to a register keeps its fields)
      if ((oc == CPUI_COPY || oc == CPUI_CAST) && !def->getIn(0)->isConstant() &&
          def->getIn(0)->getSize() == vn->getSize()) {
        vn = def->getIn(0);
        continue;
      }
      if (oc == CPUI_PTRADD && def->getIn(1)->isConstant() && def->getIn(2)->isConstant()) {
        const Varnode* c = def->getIn(1);
        off += sign_extend(c->getOffset(), c->getSize() * 8 - 1) * (int64_t)def->getIn(2)->getOffset();
        vn = def->getIn(0);
        continue;
      }
    }
    base = vn;
    return true;
  }
  return false;
}

// The near offset a 16-bit address is made from, or null when its segment is not the one the
// function was entered with (a far pointer)
Varnode* nearOffset(Varnode* addr) {
  if (!addr->isWritten() || addr->getDef()->code() != CPUI_SEGMENTOP) return addr;
  PcodeOp* seg = addr->getDef();
  const Varnode* s = seg->getIn(1);
  // (the segment the function was entered with is a register -- DS, SS; a parameter on the
  // stack is an input too, but the high word of a far pointer passed as two words: USER
  // sub_7_3B0C's `a2:a1`, its offset half typed a near structure, read a byte at a time)
  if (s->isConstant() || (s->isInput() && s->getSpace()->getType() == IPTR_PROCESSOR)) return seg->getIn(2);
  return nullptr;
}

// The four-byte variable a 16-bit far address `segment(s, o)` is made from: s its high word and o
// its low word (plus constants, added to `off`), or null
Varnode* farBase(Varnode* addr, int64_t& off) {
  if (!addr->isWritten()) return nullptr;
  PcodeOp* seg = addr->getDef();
  Varnode* s;
  Varnode* lo;
  if (seg->code() == CPUI_SEGMENTOP) {
    s = seg->getIn(1);
    if (!baseOf(seg->getIn(2), lo, off)) return nullptr;
  } else if (seg->code() == CPUI_PIECE && seg->getIn(0)->getSize() == 2 && seg->getIn(1)->getSize() == 2) {
    // (the segment operation as the rules leave it: the selector the high word, the offset the low)
    s = seg->getIn(0);
    if (!baseOf(seg->getIn(1), lo, off)) return nullptr;
  } else {
    return nullptr;
  }
  auto piece = [](Varnode* v, int at) -> Varnode* {   // v = SUBPIECE(w, at) of a 4-byte w, through copies
    for (int depth = 0; depth < 8 && v->isWritten(); ++depth) {
      PcodeOp* d = v->getDef();
      if (d->code() == CPUI_COPY) { v = d->getIn(0); continue; }
      if (d->code() == CPUI_SUBPIECE && d->getIn(0)->getSize() == 4 && (int)d->getIn(1)->getOffset() == at)
        return d->getIn(0);
      // (the high word as the rules may leave it: the low word of the 4 bytes shifted right 16,
      // the 4 bytes through a cast -- SUB42((cast)p >> 0x10, 0))
      if (at == 2 && d->code() == CPUI_SUBPIECE && d->getIn(0)->getSize() == 4 && d->getIn(1)->getOffset() == 0 &&
          d->getIn(0)->isWritten() && d->getIn(0)->getDef()->code() == CPUI_INT_RIGHT &&
          d->getIn(0)->getDef()->getIn(1)->isConstant() && d->getIn(0)->getDef()->getIn(1)->getOffset() == 16) {
        Varnode* w = d->getIn(0)->getDef()->getIn(0);
        while (w->isWritten() && (w->getDef()->code() == CPUI_CAST || w->getDef()->code() == CPUI_COPY) &&
               w->getDef()->getIn(0)->getSize() == 4)
          w = w->getDef()->getIn(0);
        return w;
      }
      return nullptr;
    }
    return nullptr;
  };
  Varnode* hi = piece(s, 2);
  Varnode* low = piece(lo, 0);
  if (hi == nullptr || low == nullptr) return nullptr;
  HighVariable* a = highOf(hi);
  if (hi != low && (a == nullptr || a != highOf(low))) return nullptr;
  return low;
}

// Is any member of h added to a value not known until run time (an index: an array, not a
// structure)?
bool indexed(HighVariable* h) {
  std::vector<const Varnode*> work;
  std::set<const Varnode*> seen;
  for (int4 i = 0; i < h->numInstances(); ++i) work.push_back(h->getInstance(i));
  while (!work.empty()) {                          // (and its copies)
    const Varnode* vn = work.back();
    work.pop_back();
    if (!seen.insert(vn).second || seen.size() > 256) continue;
    for (auto it = vn->beginDescend(); it != vn->endDescend(); ++it) {
      const PcodeOp* op = *it;
      const OpCode oc = op->code();
      if (oc == CPUI_INT_ADD || oc == CPUI_INT_SUB || oc == CPUI_PTRADD) {
        for (int4 k = 0; k < op->numInput(); ++k)
          if (op->getIn(k) != vn && !op->getIn(k)->isConstant()) return true;
      }
      if ((oc == CPUI_COPY || oc == CPUI_CAST) && op->getOut() != nullptr) work.push_back(op->getOut());
    }
  }
  return false;
}

// A field's type as one word for the `/*@S` note: its name (`int2`, `xunknown4`, `code`, another
// structure's), and for a pointer the pointed-at type's word followed by `*` -- or, a 16-bit far
// pointer (four bytes in a two-byte program), by `^`
std::string typeToken(Datatype* t, bool seg16, int depth = 0) {
  if (t == nullptr) return "xunknown1";
  if (t->getMetatype() == TYPE_PTR && depth < 4) {
    const TypePointer* p = (const TypePointer*)t;
    return typeToken(p->getPtrTo(), seg16, depth + 1) + ((seg16 && p->getSize() == 4) ? "^" : "*");
  }
  std::string n = t->getName();
  bool plain = !n.empty();
  for (char c : n)
    if (!(std::isalnum((unsigned char)c) || c == '_')) plain = false;
  if (!plain) return "xunknown" + std::to_string(t->getSize() > 0 ? t->getSize() : 1);
  return n;
}

std::string hexOf(int64_t v) {
  char b[24];
  std::snprintf(b, sizeof(b), "%llx", (unsigned long long)v);
  return b;
}

// A byte read and written straight back to where it came from (`p->f_0 = p->f_0`): Windows
// probes that a caller's buffer is writable this way, under an exception handler
bool probeLoad(const PcodeOp* load) {
  const Varnode* v = load->getOut();
  if (v == nullptr || v->hasNoDescend()) return false;
  for (auto it = v->beginDescend(); it != v->endDescend(); ++it) {
    const PcodeOp* use = *it;
    if (use->code() != CPUI_STORE || use->getIn(2) != v || use->getIn(1) != load->getIn(1)) return false;
  }
  return true;
}

// Does another variable's value begin in the place the symbol is kept in, where a value of the symbol's does? The analysis run again finds a kept symbol by
// its place and the address its value begins at, and takes both for it: PROGMAN's 3:0638, a loop that begins with `inc si` -- the value SI comes round with
// and the one a step further on begin at the same address -- tested the character after the one the original does.
static bool sharesItsPlace(Funcdata* fd, const Symbol* sym) {
  for (int4 i = 0; i < sym->numEntries(); ++i) {
    const SymbolEntry* e = sym->getMapEntry(i);
    const auto* placed = dynamic_cast<const MapEntry*>(e);
    if (placed == nullptr || e->isAddrTied()) continue;
    for (VarnodeLocSet::const_iterator it = fd->beginLoc(e->getSize(), placed->getAddr()); it != fd->endLoc(e->getSize(), placed->getAddr()); ++it) {
      if ((*it)->isAnnotation() || !e->inUse((*it)->getUsePoint(*fd))) continue;
      const HighVariable* h = highOf(*it);
      // (one written into the expression that uses it, or with no name of its own, is no variable of the function's: LZEXPAND's LZSEEK keeps its structure)
      if (h == nullptr || (*it)->isImplied()) continue;
      const Symbol* other = const_cast<HighVariable*>(h)->getSymbol();
      if (other != nullptr && other != sym) return true;
    }
  }
  return false;
}

// Gather each variable's field constraints, solve them, and give the variables that are
// structures their structure. -> the notes to write before the function (empty: nothing changed)
std::string recoverStructs(Machine& m, Funcdata* fd, const Fact& f, bool seg16, bool& proto_changed, bool& changed) {
  changed = false;
  std::map<HighVariable*, Sketch> sketches;
  for (auto it = fd->beginOpAlive(); it != fd->endOpAlive(); ++it) {
    PcodeOp* op = *it;
    Varnode* addr;
    Varnode* val;
    if (op->code() == CPUI_LOAD) { addr = op->getIn(1); val = op->getOut(); }
    else if (op->code() == CPUI_STORE) { addr = op->getIn(1); val = op->getIn(2); }
    else continue;
    if (val == nullptr) continue;
    // a value read and never used, or only written back, says only that the memory is there --
    // Windows probes a caller's buffer by touching its first and last byte -- not what is in it
    if (op->code() == CPUI_LOAD && val->hasNoDescend()) continue;
    if (op->code() == CPUI_LOAD ? probeLoad(op)
                                : val->isWritten() && val->getDef()->code() == CPUI_LOAD && probeLoad(val->getDef()))
      continue;
    Varnode* base;
    int64_t off;
    HighVariable* bh;
    bool isFar = false;
    if (std::getenv("CB_DEBUG_STRUCTS")) {        // (how each access's address is made: CB_DEBUG_STRUCTS=1)
      std::ostringstream o;
      addr->printRaw(o);
      if (addr->isWritten()) {
        o << " = "; addr->getDef()->printRaw(o);
        for (int k = 0; k < addr->getDef()->numInput(); ++k) {
          Varnode* in = addr->getDef()->getIn(k);
          for (int d = 0; d < 3 && in->isWritten(); ++d) { o << "\n     in" << k << ": "; in->getDef()->printRaw(o); in = in->getDef()->getIn(0); }
        }
      }
      std::fprintf(stderr, "struct? %s\n", o.str().c_str());
    }
    if (seg16) {
      Varnode* nearAddr = nearOffset(addr);
      if (nearAddr != nullptr) addr = nearAddr;
      else if ((base = farBase(addr, off)) != nullptr) isFar = true;
      else continue;
    }
    if (isFar ? (bh = highOf(base)) == nullptr : !baseOf(addr, base, off) || (bh = highOf(base)) == nullptr) continue;
    Sketch& s = sketches[bh];
    if (isFar) s.farSeen = true;
    if (!s.fields.empty() && s.isFar != isFar) { s.bad = s.mixed = true; continue; }   // (near and far at once: neither)
    s.isFar = isFar;
    if (off < 0 || off > 0xffff) { s.bad = true; continue; }
    auto at = s.fields.find(off);
    if (at != s.fields.end() && at->second.size != val->getSize()) { s.bad = true; continue; }
    if (at == s.fields.end()) s.fields[off] = {val->getSize(), highOf(val) ? highOf(val)->getType() : nullptr};
  }
  std::string notes;
  const int ptr_size = seg16 ? 2 : (int)m.getDefaultDataSpace()->getAddrSize();
  ScopeLocal* loc = fd->getScopeLocal();
  FuncProto& fp = fd->getFuncProto();
  // the variables that are structures, in an order that does not depend on where the analysis's
  // objects happen to sit in memory: parameters by position, then locals by name
  struct Candidate { Symbol* sym; bool param; int index; std::string name; const Sketch* sketch; int64_t end; };
  std::vector<Candidate> found;
  for (auto& kv : sketches) {
    HighVariable* h = kv.first;
    const Sketch& s = kv.second;
    if (s.bad || s.fields.size() < 2 || h->getInstance(0)->getSize() != (s.isFar ? 4 : ptr_size)) continue;
    // a variable the code sets to a small number is a count, not where a structure is (`mov cx, 0Dh` / `rep movsw`, a copy
    // the analysis turned into a loop through CX): no structure a pointer reaches sits in the first 256 bytes of a segment
    bool counted = false;
    for (int i = 0; i < h->numInstances() && !counted; ++i) {
      Varnode* v = h->getInstance(i);
      if (!v->isWritten() || v->getDef()->code() != CPUI_COPY || !v->getDef()->getIn(0)->isConstant()) continue;
      const uintb k = v->getDef()->getIn(0)->getOffset();
      counted = k != 0 && k < 0x100;
    }
    if (counted) continue;
    Symbol* sym = h->getSymbol();
    // (the function's own: a global is every function's, and not this one's to type)
    if (sym == nullptr || sym->getScope() != loc || indexed(h)) continue;
    Datatype* now = h->getType();
    if (now->getMetatype() == TYPE_PTR && ((TypePointer*)now)->getPtrTo()->getMetatype() == TYPE_STRUCT) continue;
    int64_t end = 0;
    bool overlap = false;
    for (const auto& fu : s.fields) {
      if (fu.first < end) overlap = true;
      end = fu.first + fu.second.size;
    }
    if (overlap) continue;
    const bool param = sym->getCategory() == Symbol::function_parameter;
    const int index = param ? (int)sym->getCategoryIndex() : -1;
    if (param && index >= fp.numParams()) continue;
    if (!param && sharesItsPlace(fd, sym)) continue;
    found.push_back({sym, param, index, sym->getName(), &s, end});
  }
  std::sort(found.begin(), found.end(), [](const Candidate& x, const Candidate& y) {
    if (x.param != y.param) return x.param;
    if (x.index != y.index) return x.index < y.index;
    return x.name < y.name;
  });
  std::map<int, Datatype*> param_types;            // parameter position -> its new type
  std::set<const Symbol*> done;
  for (const Candidate& c : found) {
    if (!done.insert(c.sym).second) continue;      // (two variables of one symbol: typed once)
    std::string name = "s_" + f.name + "_" +
                       (!c.name.empty() ? c.name : c.param ? "p" + std::to_string(c.index + 1) : std::string("v"));
    for (char& ch : name)                          // (a C name: a decorated function's `?`, `@` ...)
      if (!(std::isalnum((unsigned char)ch) || ch == '_')) ch = '_';
    if (m.types->findByName(name) != nullptr) continue;
    // (two registers kept as one value, whose first half is followed: no pointer as a whole)
    if (!c.param && c.sym->getType()->getSize() != (c.sketch->isFar ? 4 : ptr_size)) continue;
    TypeStruct* st = m.types->getTypeStruct(name);
    std::vector<TypeField> fields;
    std::string line = "/*@S " + name + " " + std::to_string(c.end);
    int4 id = 0;
    for (const auto& fu : c.sketch->fields) {
      Datatype* ft = fu.second.type;
      if (ft == nullptr || ft->getSize() != fu.second.size || ft->getMetatype() == TYPE_STRUCT ||
          ft->getMetatype() == TYPE_ARRAY || ft->getMetatype() == TYPE_UNION || ft->getMetatype() == TYPE_PARTIALSTRUCT)
        ft = m.types->getBase(fu.second.size, TYPE_UNKNOWN);
      fields.emplace_back(id++, (int4)fu.first, "f_" + hexOf(fu.first), ft);
      line += " " + hexOf(fu.first) + ":" + std::to_string(fu.second.size) + ":" +
              typeToken(ft, seg16);
    }
    m.types->assignFixedFields(st, fields, (int4)c.end);
    Datatype* ptr = m.types->getTypePointer(c.sketch->isFar ? 4 : ptr_size, st, m.getDefaultDataSpace()->getWordSize());
    if (c.param) {
      param_types[c.index] = ptr;
    } else {
      loc->retypeSymbol(c.sym, ptr);
      loc->setAttribute(c.sym, Varnode::typelock);
    }
    changed = true;
    notes += line + " */\n";
  }
  // Two 2-byte parameters that are one far pointer's halves -- the code reaches memory at
  // segment:offset with the segment one parameter and the offset (plus a constant) the one just
  // before it on the stack -- are that far pointer: the code loaded them apart (`mov bx, [bp+6]` /
  // `mov es, [bp+8]`), as Microsoft C does when it keeps the offset for a while, but the source
  // passed one pointer, and every caller pushes it as one.
  std::set<int> far_pairs;                         // (the offset's position; the segment's is the next)
  if (seg16) {
    auto param_index = [&](Varnode* v) -> int {
      for (int d = 0; d < 8 && v->isWritten() &&
                      (v->getDef()->code() == CPUI_COPY || v->getDef()->code() == CPUI_CAST); ++d)
        v = v->getDef()->getIn(0);
      if (!v->isInput() || v->getSize() != 2) return -1;
      HighVariable* h = highOf(v);
      Symbol* sym = h != nullptr ? h->getSymbol() : nullptr;
      if (sym == nullptr || sym->getScope() != loc || sym->getCategory() != Symbol::function_parameter) return -1;
      return (int)sym->getCategoryIndex();
    };
    for (auto it = fd->beginOpAlive(); it != fd->endOpAlive(); ++it) {
      PcodeOp* op = *it;
      Varnode *sv, *ov;
      if (op->code() == CPUI_SEGMENTOP) { sv = op->getIn(1); ov = op->getIn(2); }
      else if (op->code() == CPUI_PIECE && op->getIn(0)->getSize() == 2 && op->getIn(1)->getSize() == 2 &&
               op->getOut()->getSize() == 4) {
        // (only an address: a 4-byte value that is loaded or stored through)
        bool address = false;
        for (auto d = op->getOut()->beginDescend(); d != op->getOut()->endDescend(); ++d)
          if (((*d)->code() == CPUI_LOAD || (*d)->code() == CPUI_STORE) && (*d)->getIn(1) == op->getOut()) address = true;
        if (!address) continue;
        sv = op->getIn(0); ov = op->getIn(1);
      } else continue;
      Varnode* lo;
      int64_t off;
      if (!baseOf(ov, lo, off)) continue;
      const int si = param_index(sv), oi = param_index(lo);
      if (si >= 0 && oi >= 0 && si == oi + 1 && si < fp.numParams() &&
          fp.getParam(oi)->getAddress().getOffset() + 2 == fp.getParam(si)->getAddress().getOffset())
        far_pairs.insert(oi);
    }
  }
  // A 4-byte parameter the code reaches memory through as a far pointer, but that is no structure
  // (one field, a field before it, an index): a far pointer to bytes. Left a 4-byte number, every
  // access is written as its two halves put back together (MK_FP(p >> 16, (int)p + 2)), which no
  // compiler turns back into the original's `les bx, p` -- with the pointer, `*(int far *)(p + 2)`.
  if (seg16) {
    for (auto& kv : sketches) {
      const Sketch& s = kv.second;
      HighVariable* h = kv.first;
      if (!s.farSeen || s.mixed || h->getInstance(0)->getSize() != 4) continue;
      Symbol* sym = h->getSymbol();
      if (sym == nullptr || sym->getScope() != loc || sym->getCategory() != Symbol::function_parameter) continue;
      const int index = (int)sym->getCategoryIndex();
      if (index >= fp.numParams() || param_types.count(index)) continue;
      if (h->getType()->getMetatype() == TYPE_PTR) continue;
      param_types[index] = m.types->getTypePointer(4, m.types->getTypeVoid(),
                                                   m.getDefaultDataSpace()->getWordSize());
      changed = true;
    }
  }
  if (!param_types.empty() || !far_pairs.empty()) {
    // a parameter's type is part of the prototype: lock the prototype as it now stands, with
    // those parameters pointers to their structures, and the far pointers' halves joined -- all
    // at once (setting the prototype makes its parameters' symbols anew)
    PrototypePieces pieces;
    pieces.model = m.getModel(fp.getModelName());
    pieces.name = f.name;
    pieces.outtype = fp.getOutputType();
    pieces.firstVarArgSlot = fp.isDotdotdot() ? fp.numParams() - (int4)far_pairs.size() : -1;
    // (in storage of its own each parameter stays where it was, typed anew, a joined pointer where its offset was: the model's own places
    // gave NETDI's 47:00D6, BX and four words with a pointer in the first two, its last stack word as BX)
    std::vector<ParameterPieces> custom;
    auto keep_place = [&](const Address& at) {
      ParameterPieces place;
      place.addr = at;
      place.type = pieces.intypes.back();
      place.flags = 0;
      custom.push_back(place);
    };
    for (int4 i = 0; i < fp.numParams(); ++i) {
      ProtoParameter* p = fp.getParam(i);
      if (far_pairs.count(i) && !param_types.count(i) && !param_types.count(i + 1)) {
        pieces.intypes.push_back(m.types->getTypePointer(4, m.types->getTypeVoid(),
                                                         m.getDefaultDataSpace()->getWordSize()));
        pieces.innames.push_back(p->getName());
        keep_place(p->getAddress());
        ++i;                                       // (its segment: part of it now)
        changed = true;
        continue;
      }
      auto nt = param_types.find(i);
      // (a far pointer whose segment is a parameter of its own takes that one's place too, or it is not retyped: kept beside it, every parameter after
      // stood a word further on, and SETUPX's 5:4074 took 20 bytes of the 18 its callers push)
      if (nt != param_types.end() && seg16 && nt->second->getSize() == 4 && p->getType()->getSize() == 2) {
        const ProtoParameter* next = i + 1 < fp.numParams() ? fp.getParam(i + 1) : nullptr;
        if (next != nullptr && next->getType()->getSize() == 2 && !param_types.count(i + 1) && next->getAddress() == p->getAddress() + 2) {
          pieces.intypes.push_back(nt->second);
          pieces.innames.push_back(p->getName());
          keep_place(p->getAddress());
          ++i;
          continue;
        }
        nt = param_types.end();
      }
      pieces.intypes.push_back(nt != param_types.end() ? nt->second : p->getType());
      pieces.innames.push_back(p->getName());
      keep_place(p->getAddress());
    }
    if (std::getenv("CB_DEBUG_STRUCTS")) {
      for (int4 i = 0; i < fp.numParams(); ++i)
        std::fprintf(stderr, "before %d %s @%llx size %d\n", i, fp.getParam(i)->getName().c_str(),
                     (unsigned long long)fp.getParam(i)->getAddress().getOffset(), fp.getParam(i)->getSize());
    }
    const int4 pop = fp.getExtraPop();
    const bool out_locked = fp.isOutputLocked();
    const bool own_storage = fp.hasCustomStorage();
    fp.setPieces(pieces);
    if (own_storage) fp.setCustomInputs(custom, pieces.innames);
    if (std::getenv("CB_DEBUG_STRUCTS")) {
      for (int4 i = 0; i < fp.numParams(); ++i)
        std::fprintf(stderr, "after %d %s @%llx size %d\n", i, fp.getParam(i)->getName().c_str(),
                     (unsigned long long)fp.getParam(i)->getAddress().getOffset(), fp.getParam(i)->getSize());
    }
    fp.setExtraPop(pop);
    fp.setInputLock(true);
    fp.setOutputLock(out_locked);
    fp.setModelLock(true);
    proto_changed = true;
  }
  return notes;
}

// A local no type was found for as a whole, while the value kept in it is known to be signed -- a long whose halves are set apart -- is declared signed: declared
// undefined it is unsigned to the compiler, and the comparisons, printed without a cast since the value needs none, were never below zero (SYSDETMG's
// 4:718A, `if (xStack_6 < 0)`).
static void declareSigned(Funcdata* fd) {
  ScopeLocal* loc = fd->getScopeLocal();
  std::map<Symbol*, std::pair<Datatype*, bool>> found;   // (its signed type; whether some value of it is of another)
  for (VarnodeLocSet::const_iterator it = fd->beginLoc(); it != fd->endLoc(); ++it) {
    HighVariable* h = highOf(*it);
    Symbol* sym = h != nullptr ? h->getSymbol() : nullptr;
    if (sym == nullptr || sym->getScope() != loc || sym->getCategory() == Symbol::function_parameter || sym->isTypeLocked()) continue;
    Datatype* declared = sym->getType();
    if (declared == nullptr || declared->getMetatype() != TYPE_UNKNOWN || (*it)->getSize() != declared->getSize() || h->getSymbolOffset() > 0) continue;
    Datatype* ct = h->getType();
    std::pair<Datatype*, bool>& f = found[sym];
    if (ct->getMetatype() == TYPE_INT) f.first = ct;
    else if (ct->getMetatype() != TYPE_UNKNOWN) f.second = true;
  }
  for (const auto& [sym, f] : found)
    if (f.first != nullptr && !f.second) loc->retypeSymbol(sym, f.first);
}

// A local no type was found for as a whole -- its halves are read or set apart -- while every value kept in it whole is a float is declared one: 32-bit code
// passes a double by its two words, and the place it was computed in was an `xunknown8` (the 3D savers' `sprintf(line, "%4.1f pps", rate)`).
static void declareFloats(Funcdata* fd) {
  ScopeLocal* loc = fd->getScopeLocal();
  std::map<Symbol*, std::pair<Datatype*, bool>> found;   // (its float type; whether some value of it is of another)
  for (VarnodeLocSet::const_iterator it = fd->beginLoc(); it != fd->endLoc(); ++it) {
    HighVariable* h = highOf(*it);
    Symbol* sym = h != nullptr ? h->getSymbol() : nullptr;
    if (sym == nullptr || sym->getScope() != loc || sym->getCategory() == Symbol::function_parameter || sym->isTypeLocked()) continue;
    Datatype* declared = sym->getType();
    if (declared == nullptr || declared->getMetatype() != TYPE_UNKNOWN || (declared->getSize() != 4 && declared->getSize() != 8)) continue;
    if ((*it)->getSize() != declared->getSize() || h->getSymbolOffset() > 0) continue;
    Datatype* ct = h->getType();
    std::pair<Datatype*, bool>& f = found[sym];
    if (ct->getMetatype() == TYPE_FLOAT) f.first = ct;
    else if (ct->getMetatype() != TYPE_UNKNOWN) f.second = true;
  }
  for (const auto& [sym, f] : found)
    if (f.first != nullptr && !f.second) loc->retypeSymbol(sym, f.first);
}

// Decompile the i-th function to write, onto `out`: its marker, what it touches, its C
void decompileOne(Analysis& a, const Description& d, size_t i, std::ostream& out) {
  Machine& m = *a.m;
  auto& t = a.todo[i];
  AddrSpace* code = m.getDefaultCodeSpace();
  m.print->setOutputStream(&out);
  out << "/*@@ " << t.second.name << " " << std::hex << t.second.va << std::dec << " */" << std::endl;
  governor::begin_function();
  // Its prototype as the description set it, put back once it is written. The analysis commits
  // what it found to the function's own prototype -- an unlocked one's parameters and result, and
  // even a locked one's argument of unknown type, whose size alone is locked (VdPersistDisplay's
  // `4x` first argument read as `int4 *`) -- and every caller decompiled after it, by the same
  // analysis, then started from that. With CB_THREADS>1 which callers come after it varies from
  // run to run, and so did their C.
  ProtoSnap snap = snapProto(m, t.first->getFuncProto(), t.second.name);
  FuncProto* before = new FuncProto();
  before->copy(t.first->getFuncProto());
  bool proto_changed = true;
  try {
    // its calls through pointers: each passed the words the code pushed before it, removed
    // by the callee (Windows' drivers and callbacks are Pascal). Every call's override is
    // offered, by the call's own address: the function the description named for a call may
    // since have been found to be two, and the call belongs to the one that holds it (an
    // override at an address the function has no call at is never used).
    for (const auto& c : d.calls) {
      if (!m.hasModel(c.model)) continue;
      FuncProto* p = new FuncProto();
      p->setInternal(m.getModel(c.model), m.types->getTypeVoid());
      if (c.model == "__sysvpair") applyTwoWords(m, *p, "");
      // (an interrupt: its registers are found as any other's, only what it leaves alone is said -- and a far call whose arguments nobody could count, -1:
      // the analysis finds them, past a return address of four bytes)
      if (c.model.compare(0, 7, "__int16") == 0 || c.pop < 0) {
        t.first->getOverride().insertProtoOverride(Address(code, (uintb)c.site), p);
        continue;
      }
      PrototypePieces pieces;
      pieces.model = m.getModel(c.model);
      pieces.name = "";
      // (a 32-bit call's arguments are words of four bytes and its return address four: describe32
      // says __cdecl or __stdcall; a 16-bit one's are two-byte words, near or far)
      const int word = d.x86_32 ? 4 : 2;
      pieces.outtype = m.types->getBase(word, TYPE_UNKNOWN);
      pieces.firstVarArgSlot = -1;
      if (c.model == "__thiscall" || c.model == "__fastcall") {   // (the object, in ECX)
        pieces.intypes.push_back(m.types->getBase(4, TYPE_INT));
        pieces.innames.push_back("self");
      }
      if (c.model == "__fastcall") {   // (and the second, in EDX)
        pieces.intypes.push_back(m.types->getBase(4, TYPE_INT));
        pieces.innames.push_back("second");
      }
      for (int k = 0; k < c.pop / word; ++k) {
        pieces.intypes.push_back(m.types->getBase(word, TYPE_INT));
        pieces.innames.push_back("p" + std::to_string(k + 1));
      }
      bool result_known = false;   // (what the function called returns, where that is told: the line speaks of its arguments alone)
      if (c.callee != 0) {
        const Funcdata* callee = m.symboltab->getGlobalScope()->queryFunction(Address(code, (uintb)c.callee));
        if (callee != nullptr && callee->getFuncProto().isOutputLocked()) {
          pieces.outtype = callee->getFuncProto().getOutputType();
          result_known = true;
        }
      }
      p->setPieces(pieces);
      p->setInputLock(true);
      p->setOutputLock(result_known);
      // (the callee removes them -- or, a C function's, its caller does: only the return address)
      p->setExtraPop((c.model.find("cdecl") != std::string::npos ? 0 : c.pop) +
                     (d.x86_32 ? 4 : c.model.find("far") != std::string::npos ? 4 : 2));
      t.first->getOverride().insertProtoOverride(Address(code, (uintb)c.site), p);
    }
    // its switch jumps: each jump belongs to the function that starts last before it in its
    // segment (the 16-bit segment is the address's upper half)
    for (const auto& j : d.jumps) {
      uint64_t owner = 0;
      for (const auto& f : d.funcs)
        if (f.va <= j.site && f.va > owner && (f.va >> 16) == (j.site >> 16)) owner = f.va;
      if (owner != t.second.va) continue;
      std::vector<Address> addrs;
      for (uint64_t ta : j.targets) addrs.push_back(Address(code, (uintb)ta));
      JumpTable* jt = t.first->installJumpTable(Address(code, (uintb)j.site));
      jt->setOverride(addrs, Address(), 0, 0);
    }
    // its returns that are jumps (describe.jump_by_return: `push dx / push ax / retf`, the stack as
    // the function was entered): each a call through the address pushed, then a return -- the
    // CALL_RETURN flow override, as the Ghidra application sets it by hand -- and the call given
    // the function's own prototype, so it passes on the arguments the function was given and its
    // result is the function's. VER's sub_4_003E/008A/00D6 jump so to the LZEXPAND functions
    // GetProcAddress found; read as returns, their C returned the pointer and an uninitialised DX.
    for (uint64_t r : d.retjumps) {
      uint64_t owner = 0;
      for (const auto& f : d.funcs)
        if (f.va <= r && f.va > owner && (f.va >> 16) == (r >> 16)) owner = f.va;
      if (owner != t.second.va) continue;
      Address ra(code, (uintb)r);
      t.first->getOverride().insertFlowOverride(ra, "callreturn");
      FuncProto* own = new FuncProto();
      own->copy(t.first->getFuncProto());
      t.first->getOverride().insertProtoOverride(ra, own);
    }
    Action* act = m.allacts.getCurrent();
    act->reset(*t.first);
    act->perform(*t.first);
    std::string struct_notes;
    if (g_structs) {
      bool changed = false;
      struct_notes = recoverStructs(m, t.first, t.second, d.arch.find(":16:") != std::string::npos,
                                    proto_changed, changed);
      if (changed) {                             // analysed again, with its structures --
        governor::begin_function();              // a new analysis, with its own time and steps
        // -- its globals kept as the first analysis typed them: a structure is the function's
        // own, and a global copied to or from a variable given one took it over (GDI32
        // `piRambff4b328->f_10`, a global printed as a structure nothing declares it as)
        Scope* glb = m.symboltab->getGlobalScope();
        std::vector<Symbol*> made;
        for (MapIterator it = glb->begin(); it != glb->end(); ++it) {
          Symbol* sym = (*it)->getSymbol();
          if (!a.registered.count(sym) && !sym->isTypeLocked()) made.push_back(sym);
        }
        for (Symbol* sym : made) glb->setAttribute(sym, Varnode::typelock);
        m.clearAnalysis(t.first);
        act->reset(*t.first);
        act->perform(*t.first);
      }
    }
    if (!d.x86_32) declareSigned(t.first);
    else declareFloats(t.first);
    // every global the function touches, with its size and -- for a pointer -- the size of
    // what it points at, from whichever of its varnodes carries the type it is printed with
    std::map<std::pair<uint64_t, int>, int> globals;
    AddrSpace* ram = m.getDefaultDataSpace();
    for (VarnodeLocSet::const_iterator it = t.first->beginLoc(ram); it != t.first->endLoc(ram); ++it) {
      const Varnode* vn = *it;
      if (vn->isAnnotation()) continue;
      uint64_t va = vn->getOffset();
      // (16-bit code reaches segments that are not the module's too, by a selector it imports: KERNEL's __0040H. Their places' sizes are told as well: untold,
      // each was a word, and SETUPX's 2:9A10 set half of a far pointer there, SYSDETMG's 5:CEC8 read a byte of the ROM as two)
      if (!a.image->holds(va) && (d.x86_32 || (va >> 16) == 0)) continue;
      int& elem = globals[{va, (int)vn->getSize()}];
      Datatype* ct = vn->getType();
      try {                                              // (the type it is printed with: its variable's)
        if (vn->getHigh() != nullptr) ct = vn->getHigh()->getType();
      } catch (...) {
      }
      if ((ct == nullptr || ct->getMetatype() != TYPE_PTR)) {
        // (an unnamed global is printed from the symbol the core made for it: its type)
        const SymbolEntry* e = m.symboltab->getGlobalScope()->queryContainer(vn->getAddr(), vn->getSize(), Address());
        if (e != nullptr && e->getSymbol() != nullptr) ct = e->getSymbol()->getType();
      }
      if (ct != nullptr && ct->getMetatype() == TYPE_PTR && elem == 0)
        elem = (int)((TypePointer*)ct)->getPtrTo()->getSize();
    }
    PrintC::importsRead.clear();                    // (written first: it says which import slots the text reads)
    const std::string document = g_l2 ? l2Document(m, t.first, d.flat, nullptr) : std::string();
    for (const uintb slot : PrintC::importsRead) globals[{slot, (int)m.getDefaultCodeSpace()->getAddrSize()}];
    for (const auto& g : globals)
      out << "/*@G " << std::hex << g.first.first << std::dec << " " << g.first.second << " "
          << g.second << " */" << std::endl;
    // 16-bit code has two sizes of pointer and C text does not show which a variable is:
    // report every pointer-typed local and parameter with its size, `/*@P <name> <bytes> */`.
    if (!d.x86_32) {
      ScopeLocal* loc = t.first->getScopeLocal();
      std::set<std::string> said;
      for (MapIterator it = loc->begin(); it != loc->end(); ++it) {
        const Symbol* sym = (*it)->getSymbol();
        if (sym == nullptr || sym->getType() == nullptr) continue;
        if (sym->getType()->getMetatype() != TYPE_PTR) continue;
        if (said.insert(sym->getName()).second)
          out << "/*@P " << sym->getName() << " " << sym->getType()->getSize() << " */" << std::endl;
      }
      // ...and the function's own result, under the name `return`
      Datatype* rt = t.first->getFuncProto().getOutputType();
      if (rt != nullptr && rt->getMetatype() == TYPE_PTR)
        out << "/*@P return " << rt->getSize() << " */" << std::endl;
    }
    out << struct_notes;
    if (g_l2) out << "/*@L2 " << document << " */" << std::endl;
    if (std::getenv("CB_DUMP_PCODE")) {           // (the final p-code, one op per line: CB_DUMP_PCODE=1 with --at)
      std::ostringstream po;
      for (auto it = t.first->beginOpAlive(); it != t.first->endOpAlive(); ++it) { (*it)->printRaw(po); po << "\n"; }
      out << "/*@PCODE\n" << po.str() << "*/" << std::endl;
    }
    m.print->docFunction(t.first);
  } catch (LowlevelError& e) {
    // Code that runs past the program's last byte (a call that never returns is its end) reads zeros up to the instruction limit.
    // It says so, and not that it is too long: the callers try a function that is too long again with a limit ten times as high.
    const bool ran_out = e.explain.rfind("Flow exceeded", 0) == 0 && m.image().ranOut();
    out << "/* decompile failed: " << (ran_out ? "The code runs past the end of the program's bytes" : e.explain) << " */" << std::endl;
  }
  out << std::endl;
  governor::end_function();
  m.clearAnalysis(t.first);                      // free this function's analysis; keep its symbol
  t.first->getOverride().clear();                // ...and the call overrides it was given (they were
                                                 // kept for the whole run: every function, every call)
  // its prototype as it was before: the parameters' types (restoreProto), then everything else
  // the prototype holds -- flags, extra pop, effects, the result (FuncProto::copy)
  // (a `P` line's prototype is laid again by applyProto: a ninth argument and on are placed by
  // hand -- placeStackArguments -- which setPieces alone cannot)
  auto pl = d.protos.find(t.second.va);
  if (pl != d.protos.end()) applyProto(m, t.first, t.second.name, pl->second);
  else if (proto_changed) restoreProto(t.first->getFuncProto(), snap);
  t.first->getFuncProto().copy(*before);
  delete before;
  forgetGlobals(a);
}

std::string said(const char* format, const char* a = "", const char* b = "") {
  char text[1000];
  std::snprintf(text, sizeof text, format, a, b);
  return text;
}

struct OpenProgram : decompiler_session::Program {
  Description d;
  decompiler_session::Options options;
  std::vector<const Fact*> todo;                   // the functions to write: setUp's `todo`, in its order
  bool near16 = false;                             // (a DOS program: its near pointers say so)
  bool data_segment_known = false;
  uintb data_segment = 0;
  std::vector<uintb> import_slots;                 // d.imports' slots, in its order

  std::size_t count() const override { return todo.size(); }
  std::uint64_t address(std::size_t i) const override { return todo[i]->va; }
  const std::string& name(std::size_t i) const override { return todo[i]->name; }

  // What the analysis and the printer read from this thread, as this program has it
  void enter() const {
    g_structs = options.structs;
    g_l2 = options.l2;
    g_frame16 = options.frame16;
    g_max_instructions = options.max_instructions;
    print_near_pointers16 = near16;
    PrintC::dataSegmentKnown = data_segment_known;
    PrintC::dataSegment = data_segment;
    PrintC::importSlots = &import_slots;
    PrintC::importBase = (uintb)kExternBase;
  }
};

std::mutex set_up_lock;                            // (setting up runs the core's p-code compiler, whose parser state is global: one at a time)

}  // namespace

namespace decompiler_session {

bool start(const std::string& languages, std::string& error) {
  static std::mutex once;
  static bool started = false;
  std::lock_guard<std::mutex> lock(once);
  if (started) return true;
  try {
    startDecompilerLibrary(std::vector<std::string>{});
    SleighArchitecture::specpaths.addDir2Path(languages);
  } catch (LowlevelError& e) {
    error = e.explain;
    return false;
  }
  started = true;
  return true;
}

std::shared_ptr<const Program> read(std::istream& in, const std::string& name, const std::set<std::uint64_t>& only, const Options& options,
                                    std::string& error) {
  auto program = std::make_shared<OpenProgram>();
  program->options = options;
  Description& d = program->d;
  d.path = name;
  d.only = only;
  {
    auto spans = std::make_shared<std::vector<Span>>();
    uint64_t guard_check = 0, guard_dispatch = 0;   // (`cfg <check slot> <dispatch slot>`: Control Flow Guard's two pointers)
    std::string line;
    while (std::getline(in, line)) {
      std::vector<std::string> f = split(line);
      if (f.size() >= 2 && f[0] == "arch") d.arch = f[1];
      else if (!f.empty() && f[0] == "codeorder") d.codeOrder = true;
      else if (f.size() >= 5 && f[0] == "bytes") {
        Span s;
        s.va = strtoull(f[1].c_str(), nullptr, 16);
        if (!readFile(f[2], strtoull(f[3].c_str(), nullptr, 16), strtoull(f[4].c_str(), nullptr, 16), s.data)) {
          error = said("cannot read %s", f[2].c_str());
          return nullptr;
        }
        spans->push_back(std::move(s));
      } else if (f.size() >= 3 && (f[0] == "F" || f[0] == "I" || f[0] == "X")) {
        Fact x{strtoull(f[1].c_str(), nullptr, 16), f[2], f.size() > 3 ? atoi(f[3].c_str()) : -1,
               f.size() > 4 ? f[4] : std::string()};
        if (f.size() > 5 && !f[5].empty()) {
          x.result = atoi(f[5].c_str());
          x.result_float = f[5].back() == 'f';
        }
        if (f.size() > 6 && !f[6].empty()) {        // (a cdecl function: its arguments' sizes, `4,2,2`; a _fastcall one: `ax,bx,2`)
          std::stringstream as(f[6]);
          std::string a;
          while (std::getline(as, a, ',')) if (!a.empty()) x.args.push_back(a);
        }
        (f[0] == "I" ? d.imports : f[0] == "X" ? d.externs : d.funcs).push_back(x);
      } else if (f.size() >= 5 && f[0] == "O") {
        d.calls.push_back({strtoull(f[1].c_str(), nullptr, 16), strtoull(f[2].c_str(), nullptr, 16),
                           atoi(f[3].c_str()), f[4], f.size() > 5 ? strtoull(f[5].c_str(), nullptr, 16) : 0});
      } else if (f.size() >= 3 && f[0] == "J") {
        JumpOverride j{strtoull(f[1].c_str(), nullptr, 16), {}};
        std::stringstream ts(f[2]);
        std::string t;
        while (std::getline(ts, t, ',')) if (!t.empty()) j.targets.push_back(strtoull(t.c_str(), nullptr, 16));
        if (!j.targets.empty()) d.jumps.push_back(j);
      } else if (f.size() >= 3 && f[0] == "cfg") {
        guard_check = strtoull(f[1].c_str(), nullptr, 16);
        guard_dispatch = strtoull(f[2].c_str(), nullptr, 16);
      } else if (f.size() >= 2 && f[0] == "R") {
        d.retjumps.push_back(strtoull(f[1].c_str(), nullptr, 16));
      } else if (f[0] == "regtype") {
        if (f.size() < 4 || !typeSpecOk(f[2], &d.typeNames) || f[3].empty()) {
          error = said("bad regtype line: %s", line.c_str());
          return nullptr;
        }
        d.regtypes.push_back({f[1], f[2], f[3]});
      } else if (f.size() >= 3 && f[0] == "reg") {
        d.regs.push_back({f[1], strtoull(f[2].c_str(), nullptr, 16)});
      } else if (f.size() >= 4 && f[0] == "regat") {
        d.regsAt.push_back({strtoull(f[1].c_str(), nullptr, 16), f[2], strtoull(f[3].c_str(), nullptr, 16)});
      } else if (f.size() >= 3 && f[0] == "noargs") {   // (`noargs <va> RDX,RCX,XMM0_Qa`)
        std::stringstream as(f[2]);
        std::string a;
        while (std::getline(as, a, ',')) d.argumentsNone[strtoull(f[1].c_str(), nullptr, 16)].push_back(a);
      } else if (f.size() >= 3 && f[0] == "table") {
        d.tableLengths[strtoull(f[1].c_str(), nullptr, 16)] = static_cast<uint4>(strtoul(f[2].c_str(), nullptr, 10));
      } else if (f.size() >= 2 && f[0] == "resultread") {
        d.resultsRead.push_back(strtoull(f[1].c_str(), nullptr, 16));
      } else if (f.size() >= 3 && f[0] == "args") {   // (`args <va> RCX:8,XMM1_Qa:8,s28:4`)
        auto& places = d.argumentsRead[strtoull(f[1].c_str(), nullptr, 16)];
        std::stringstream as(f[2]);
        std::string a;
        while (std::getline(as, a, ',')) {
          const size_t colon = a.find(':');
          const int size = colon == std::string::npos || colon == 0 ? 0 : std::atoi(a.c_str() + colon + 1);
          if (size <= 0 || size > 16) {
            error = said("bad args line: %s", line.c_str());
            return nullptr;
          }
          places.emplace_back(a.substr(0, colon), size);
        }
      } else if (f.size() >= 3 && f[0] == "floatresult") {
        const int size = std::atoi(f[2].c_str());
        if (size != 4 && size != 8) {
          error = said("bad floatresult line: %s", line.c_str());
          return nullptr;
        }
        d.floatResults[strtoull(f[1].c_str(), nullptr, 16)] = size;
      } else if (f.size() >= 2 && f[0] == "noresult") {
        d.noResults.push_back(strtoull(f[1].c_str(), nullptr, 16));
      } else if (f[0] == "P") {
        Proto p;
        std::string why = "too few fields";
        if (f.size() < 4 || !parseProto(f, p, why, &d.typeNames)) {
          error = said("bad P line (%s): %s", why.c_str(), line.c_str());
          return nullptr;
        }
        d.protos[strtoull(f[1].c_str(), nullptr, 16)] = p;
      } else if (f[0] == "T") {
        StructDef sd;
        bool ok = f.size() >= 3 && typeSpecOk(f[1], nullptr) && !std::isdigit((unsigned char)f[1][0]) &&
                  f[1][0] != '*' && f[1][0] != '[';
        if (ok) { sd.name = f[1]; sd.size = (int)strtol(f[2].c_str(), nullptr, 16); }
        ok = ok && sd.size > 0;
        for (size_t i = 3; ok && i < f.size(); ++i) {
          if (f[i].empty()) continue;
          size_t a = f[i].find(':'), b = a == std::string::npos ? a : f[i].find(':', a + 1);
          if (b == std::string::npos) { ok = false; break; }
          FieldDef fd{(int)strtol(f[i].substr(0, a).c_str(), nullptr, 16), f[i].substr(a + 1, b - a - 1), f[i].substr(b + 1)};
          ok = typeSpecOk(fd.spec, &d.typeNames) && !fd.name.empty();
          sd.fields.push_back(fd);
        }
        if (!ok) { error = said("bad T line: %s", line.c_str()); return nullptr; }
        d.structs.push_back(sd);
      } else if (f[0] == "G") {
        if (f.size() < 4 || !typeSpecOk(f[2], &d.typeNames) || f[3].empty()) {
          error = said("bad G line: %s", line.c_str());
          return nullptr;
        }
        d.globals.push_back({strtoull(f[1].c_str(), nullptr, 16), f[2], f[3], f.size() > 4 ? f[4] : std::string()});
      }
    }
    if (guard_check || guard_dispatch) unguardCalls(*spans, d.arch.find(":64:") != std::string::npos, guard_check, guard_dispatch);
    d.spans = spans;
  }
  for (const auto& n : d.typeNames) {              // every structure a type names is defined
    bool found = false;
    for (const auto& sd : d.structs) found = found || sd.name == n;
    if (!found) { error = said("no T line defines %s", n.c_str()); return nullptr; }
  }
  if (d.arch.empty() || d.spans->empty()) { error = said("the description names no arch or no bytes"); return nullptr; }
  d.x86_32 = d.arch.rfind("x86:LE:32", 0) == 0;
  d.flat = d.arch.rfind("x86:LE:16", 0) != 0;      // (PowerPC's L2 too: flat pointers, a function by its address)
  program->near16 = d.arch.find(":16:Real Mode") != std::string::npos;
  for (const Fact& f : d.imports) program->import_slots.push_back((uintb)f.va);
  for (const auto& r : d.regs)
    if (r.first == "DS") {
      program->data_segment_known = true;
      program->data_segment = (uintb)r.second;
    }
  for (const Fact& f : d.funcs)
    if (f.model != "inline" && (d.only.empty() || d.only.count(f.va))) program->todo.push_back(&f);
  return program;
}

struct Analyst::Parts {
  std::shared_ptr<const OpenProgram> program;
  Analysis analysis;
};

Analyst::Analyst(std::shared_ptr<const Program> program) : parts_(new Parts) {
  parts_->program = std::static_pointer_cast<const OpenProgram>(std::move(program));
  std::lock_guard<std::mutex> lock(set_up_lock);
  parts_->program->enter();
  try {
    setUp(parts_->analysis, parts_->program->d);
  } catch (LowlevelError& e) {
    throw std::runtime_error(e.explain);
  } catch (DecoderError& e) {
    throw std::runtime_error(e.explain);
  }
  if (parts_->analysis.todo.size() != parts_->program->count()) throw std::runtime_error("the analysis lists other functions than the program");
}

Analyst::~Analyst() = default;

void Analyst::decompile(std::size_t i, std::ostream& out) {
  parts_->program->enter();
  decompileOne(parts_->analysis, parts_->program->d, i, out);
}

std::string Analyst::messages() const { return parts_->analysis.errs.str(); }

}  // namespace decompiler_session
