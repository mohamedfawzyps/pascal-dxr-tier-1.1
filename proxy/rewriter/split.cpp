// The split at a query (0.84.0): split.py in phase5/rewriter says what this
// does and why; this is its port, held byte-identical.
#include "split.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "ll_model.h"

namespace rq {

// rq_lower.cpp, rg_host.cpp.
bool SplitIsSm66(const std::string& t);
std::set<std::string> SplitTypeNames(const std::string& t);
std::vector<std::string> SplitOperands(const llm::Instr& i, const std::set<std::string>& t);
std::string ResolveAttrs(const std::string& in, std::string* err);
std::vector<std::string> RgDropUnusedDeclarations(const std::vector<std::string>& lines);

namespace {

const unsigned kSpace = 0x7FFF0000u;
const char* kResRet = "%dx.types.ResRet.i32";
const char* kRab = "%struct.RWByteAddressBuffer";
const char* kHandle = "%dx.types.Handle";
const unsigned kHdr = 32;   // the group counts, the round (0.88.0, at 12), again (at 16)

bool QueryOp(int op) { return op >= 178 && op < 216; }
// A pixel shader (0.91.0): ops only a pixel shader has, which the query part,
// a compute shader, cannot run; and what takes a derivative across the quad.
bool PsOnly(int op) {
    static const std::set<int> k = { 4, 5, 60, 61, 64, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 122, 123,
                                     137, 221 };
    return k.count(op) != 0;
}
bool PsQuad(int op) {
    static const std::set<int> k = { 60, 61, 64, 81, 83, 84, 85, 86, 122, 123 };
    return k.count(op) != 0;
}
// Dwords of a node before its fields: x, y, primitive, sample, instance, the
// draw (0.93.0), the emit behind a geometry shader (0.98.0), next.
const unsigned kPsKey = 8;
// Pure instructions a pixel shader's later part makes again from its inputs.
bool Pure(const std::string& body) {
    static const char* k[] = { "add ", "sub ", "mul ", "shl ", "lshr ", "ashr ", "and ", "or ", "xor ", "fadd ",
                               "fsub ", "fmul ", "fdiv ", "frem ", "icmp ", "fcmp ", "select ", "zext ", "sext ",
                               "trunc ", "fpext ", "fptrunc ", "fptoui ", "fptosi ", "uitofp ", "sitofp ",
                               "bitcast ", "extractvalue " };
    for (const char* p : k)
        if (body.compare(0, std::strlen(p), p) == 0) return true;
    return false;
}
bool RebuildOp(int op) {
    static const std::set<int> k = { 57, 59, 160, 216, 217, 218, 93, 94, 95, 96 };
    return k.count(op) != 0;
}
bool StartsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }
std::string Join(const std::vector<std::string>& v) {
    std::string o;
    for (size_t i = 0; i < v.size(); ++i) { if (i) o += "\n"; o += v[i]; }
    return o;
}
std::string Strip(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::string TypeOf(const llm::Instr& i) {
    std::string b = i.body;
    const size_t cut = b.find(';');
    if (cut != std::string::npos) b = b.substr(0, cut);
    b = Strip(b);
    std::smatch m;
    static const std::regex kCall(R"RX(^call\s+(?:fast\s+)?(\S+)\s+@)RX");
    static const std::regex kPhiLoad(R"RX(^(?:phi|load)\s+(\S+?),?\s)RX");
    static const std::regex kExtract(R"RX(^extractvalue\s+(%[\w.$-]+)\s)RX");
    static const std::regex kCmp(R"RX(^(?:icmp|fcmp)\s)RX");
    static const std::regex kCast(R"RX(^(?:zext|sext|trunc|uitofp|sitofp|fptoui|fptosi|fpext|fptrunc|bitcast)\s+\S+\s+\S+\s+to\s+(\S+))RX");
    static const std::regex kSelect(R"RX(^select\s+i1\s+[^,]+,\s*(\S+)\s)RX");
    static const std::regex kBin(R"RX(^(?:add|sub|mul|udiv|sdiv|urem|srem|shl|lshr|ashr|and|or|xor|fadd|fsub|fmul|fdiv|frem)(?:\s+(?:nuw|nsw|exact|fast|nnan|ninf|nsz|arcp))*\s+(\S+)\s)RX");
    if (std::regex_search(b, m, kCall)) return m[1].str();
    const std::string b2 = b + " ";
    if (std::regex_search(b2, m, kPhiLoad)) return m[1].str();
    if (std::regex_search(b, m, kExtract)) {
        const std::string agg = m[1].str();
        const std::string suffix = agg.substr(agg.rfind('.') + 1);
        static const std::map<std::string, std::string> kMap = {
            { "i32", "i32" }, { "f32", "float" }, { "f16", "half" }, { "i16", "i16" },
            { "f64", "double" }, { "i64", "i64" }, { "i1", "i1" } };
        auto it = kMap.find(suffix);
        return it == kMap.end() ? "" : it->second;
    }
    if (std::regex_search(b, m, kCmp)) return "i1";
    if (std::regex_search(b, m, kCast)) return m[1].str();
    if (std::regex_search(b, m, kSelect)) return m[1].str();
    if (std::regex_search(b, m, kBin)) return m[1].str();
    return "";
}

int Dwords(const std::string& t) {
    if (t == "i1" || t == "i16" || t == "i32" || t == "half" || t == "float") return 1;
    if (t == "i64" || t == "double") return 2;
    return 0;
}

int Align(const std::string& el) {
    if (el == "i16" || el == "half") return 2;
    if (el == "i64" || el == "double") return 8;
    return 4;
}

// A local variable's alloca: a scalar (n 0) or a one-dimensional array of
// scalars, as DXC leaves them; ok false for any other.
struct AllocaShapeT {
    bool ok = false;
    std::string ty, el;
    unsigned n = 0;
};
AllocaShapeT AllocaShape(const llm::Instr& i) {
    static const std::regex kA(R"(^alloca\s+(\[(\d+) x (\w+)\]|(\w+))\s*(?:,|$))");
    AllocaShapeT s;
    std::string b = i.body;
    while (!b.empty() && (b.front() == ' ' || b.front() == '\t')) b.erase(b.begin());
    while (!b.empty() && (b.back() == ' ' || b.back() == '\t' || b.back() == '\r')) b.pop_back();
    std::smatch m;
    if (!std::regex_search(b, m, kA)) return s;
    s.ty = m[1].str();
    if (s.ty[0] == '[') { s.n = (unsigned)std::stoul(m[2].str()); s.el = m[3].str(); }
    else s.el = m[4].str();
    s.ok = Dwords(s.el) != 0;
    return s;
}

std::map<std::string, std::set<std::string>> PostDominators(const llm::Function& fn) {
    std::vector<std::string> labels;
    std::map<std::string, std::vector<std::string>> succ;
    for (const auto& b : fn.blocks) { labels.push_back(b.label); succ[b.label] = b.Successors(); }
    std::set<std::string> all(labels.begin(), labels.end());
    std::set<std::string> exits;
    for (const auto& l : labels) if (succ[l].empty()) exits.insert(l);
    std::map<std::string, std::set<std::string>> pdom;
    for (const auto& l : labels) pdom[l] = all;
    for (const auto& e : exits) pdom[e] = { e };
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto it = labels.rbegin(); it != labels.rend(); ++it) {
            const std::string& l = *it;
            if (exits.count(l)) continue;
            std::set<std::string> nw;
            bool firstSet = true;
            for (const auto& s : succ[l]) {
                if (!pdom.count(s)) continue;
                if (firstSet) { nw = pdom[s]; firstSet = false; }
                else {
                    std::set<std::string> x;
                    for (const auto& v : nw) if (pdom[s].count(v)) x.insert(v);
                    nw = x;
                }
            }
            nw.insert(l);
            if (nw != pdom[l]) { pdom[l] = nw; changed = true; }
        }
    }
    return pdom;
}

std::set<std::string> Reach(const llm::Function& fn, const std::string& start, const std::string* stop) {
    std::map<std::string, std::vector<std::string>> succ;
    for (const auto& b : fn.blocks) succ[b.label] = b.Successors();
    std::set<std::string> seen = { start };
    std::vector<std::string> stack = { start };
    while (!stack.empty()) {
        const std::string cur = stack.back();
        stack.pop_back();
        for (const auto& s : succ[cur]) {
            if ((stop && s == *stop) || seen.count(s)) continue;
            seen.insert(s);
            stack.push_back(s);
        }
    }
    return seen;
}

std::map<int, std::string> Md(const std::string& text) {
    static const std::regex kNode(R"(^!(\d+) = (?:distinct )?!\{(.*)\}\s*$)");
    std::map<int, std::string> md;
    std::smatch m;
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_match(l, m, kNode)) md[std::stoi(m[1].str())] = m[2].str();
    return md;
}

bool NumThreads(const std::string& text, unsigned out[3], std::string* why) {
    static const std::regex kEp(R"(^!dx\.entryPoints = !\{!(\d+)\})");
    std::smatch m;
    int ep = -1;
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, m, kEp)) { ep = std::stoi(m[1].str()); break; }
    auto md = Md(text);
    if (ep >= 0 && md.count(ep)) {
        auto entry = llm::SplitArgs(md[ep]);
        if (entry.size() >= 5 && entry[4] != "null") {
            auto props = llm::SplitArgs(md[std::stoi(entry[4].substr(1))]);
            for (size_t k = 0; k + 1 < props.size(); k += 2)
                if (props[k] == "i32 4") {
                    auto v = llm::SplitArgs(md[std::stoi(props[k + 1].substr(1))]);
                    for (int c = 0; c < 3 && c < (int)v.size(); ++c)
                        out[c] = (unsigned)std::stoul(v[c].substr(v[c].find(' ') + 1));
                    return true;
                }
        }
    }
    *why = "the compute shader declares no numthreads";
    return false;
}

// What the "; Function Attrs:" line before an added declaration says, which
// the lowering reads when it drops a declaration it no longer needs.
std::string AttrText(const std::string& ph) {
    if (ph == "#RQRO") return "nounwind readonly";
    if (ph == "#RQNW") return "nounwind";
    if (ph == "#RQNONE") return "nounwind readnone";
    return "noduplicate nounwind";   // #SPBAR
}

// A resource the part makes no handle for leaves its records, the rest
// renumbered (at 6.5 their handles' range ids with them): lowered into a
// library an unused one is an unused global, which the validator refuses.
std::string DropUnusedResources(const std::string& text, const std::string& fbody, bool sm66) {
    auto md = Md(text);
    static const std::regex kRes(R"(^!dx\.resources = !\{!(\d+)\})");
    int rid = -1;
    std::smatch m;
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, m, kRes)) { rid = std::stoi(m[1].str()); break; }
    if (rid < 0) return text;
    auto groups = llm::SplitArgs(md[rid]);
    std::map<int, std::string> nodes;
    std::map<std::pair<int, int>, int> remap;
    auto join = [](const std::vector<std::string>& v) {
        std::string s;
        for (size_t i = 0; i < v.size(); ++i) { if (i) s += ", "; s += v[i]; }
        return s;
    };
    auto field = [](const std::string& f) { return f.substr(f.find(' ') + 1); };
    for (int c = 0; c < (int)groups.size(); ++c) {
        if (groups[c] == "null") continue;
        const int gid = std::stoi(groups[c].substr(1));
        const auto recs = llm::SplitArgs(md[gid]);
        std::vector<std::string> kept;
        for (const auto& r : recs) {
            auto f = llm::SplitArgs(md[std::stoi(r.substr(1))]);
            const int old = std::stoi(field(f[0]));
            bool used;
            if (sm66) {
                const std::string lo = field(f[4]), space = field(f[3]);
                const std::regex pat("%dx\\.types\\.ResBind \\{ i32 " + lo + ", i32 [^,]+, i32 " + space +
                                     ", i8 " + std::to_string(c) + " \\}");
                used = std::regex_search(fbody, pat) ||
                       (lo == "0" && space == "0" && c == 0 &&
                        fbody.find("%dx.types.ResBind zeroinitializer") != std::string::npos);
            } else {
                used = fbody.find("@dx.op.createHandle(i32 57, i8 " + std::to_string(c) + ", i32 " +
                                  std::to_string(old) + ",") != std::string::npos;
            }
            if (!used) continue;
            const int nw = (int)kept.size();
            kept.push_back(r);
            remap[{ c, old }] = nw;
            if (nw != old) {
                f[0] = "i32 " + std::to_string(nw);
                nodes[std::stoi(r.substr(1))] = join(f);
            }
        }
        if (kept.size() != recs.size()) {
            if (!kept.empty()) nodes[gid] = join(kept);
            else groups[c] = "null";
        }
    }
    nodes[rid] = join(groups);
    static const std::regex kNodeHead(R"(^!(\d+) = !\{)");
    std::vector<std::string> out;
    for (auto l : llm::SplitLines(text)) {
        if (std::regex_search(l, m, kNodeHead)) {
            auto it = nodes.find(std::stoi(m[1].str()));
            if (it != nodes.end()) l = "!" + m[1].str() + " = !{" + it->second + "}";
        }
        out.push_back(l);
    }
    std::string t = Join(out);
    if (!sm66) {
        static const std::regex kCh(R"((@dx\.op\.createHandle\(i32 57, i8 (\d), i32 )(\d+),)");
        std::string r;
        auto begin = t.cbegin();
        std::smatch hm;
        while (std::regex_search(begin, t.cend(), hm, kCh)) {
            r.append(begin, hm[0].first);
            const int c = std::stoi(hm[2].str()), old = std::stoi(hm[3].str());
            auto it = remap.find({ c, old });
            r += hm[1].str() + std::to_string(it == remap.end() ? old : it->second) + ",";
            begin = hm[0].second;
        }
        r.append(begin, t.cend());
        t = r;
    }
    return t;
}

std::string ScratchRecord(const std::string& text, std::string* why) {
    auto md = Md(text);
    int nxt = md.empty() ? 0 : md.rbegin()->first + 1;
    std::vector<std::string> added;
    auto node = [&](const std::string& body) {
        const int nid = nxt++;
        added.push_back("!" + std::to_string(nid) + " = !{" + body + "}");
        return nid;
    };
    auto rewrite = [](const std::string& t, int nid, const std::string& body) {
        const std::regex pat("^!" + std::to_string(nid) + " = !\\{");
        std::vector<std::string> out;
        for (const auto& l : llm::SplitLines(t))
            out.push_back(std::regex_search(l, pat) ? "!" + std::to_string(nid) + " = !{" + body + "}" : l);
        return Join(out);
    };
    static const std::regex kRes(R"(^!dx\.resources = !\{!(\d+)\})");
    int rid = -1;
    std::smatch m;
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, m, kRes)) { rid = std::stoi(m[1].str()); break; }
    if (rid < 0) { *why = "a compute shader with no resources"; return ""; }
    auto groups = llm::SplitArgs(md[rid]);
    std::vector<std::string> uavs;
    if (groups[1] != "null") uavs = llm::SplitArgs(md[std::stoi(groups[1].substr(1))]);
    const int rec = node("i32 " + std::to_string(uavs.size()) + ", " + kRab + "* undef, !\"\", i32 " +
                         std::to_string(kSpace) + ", i32 0, i32 1, i32 11, i1 false, i1 false, i1 false, null");
    std::string t = text;
    const std::string id = std::to_string(uavs.size());
    for (size_t at = t.find("@UAVID@"); at != std::string::npos; at = t.find("@UAVID@", at))
        t.replace(at, 7, id);
    std::vector<std::string> list = uavs;
    list.push_back("!" + std::to_string(rec));
    std::string joined;
    for (size_t i = 0; i < list.size(); ++i) { if (i) joined += ", "; joined += list[i]; }
    const int lst = node(joined);
    groups[1] = "!" + std::to_string(lst);
    std::string gj;
    for (size_t i = 0; i < groups.size(); ++i) { if (i) gj += ", "; gj += groups[i]; }
    t = rewrite(t, rid, gj);
    while (!t.empty() && t.back() == '\n') t.pop_back();
    return t + "\n" + Join(added) + "\n";
}

const char* const kDrawCb = "%sp.drawcb";

// split.py's _draw_record: the draw's root constant's CBV record (0.94.0), b0
// in the split's space, 4 bytes, after the module's own CBVs.
std::string DrawRecord(const std::string& text) {
    auto md = Md(text);
    const int nxt = md.rbegin()->first + 1;
    static const std::regex kRes(R"(^!dx\.resources = !\{!(\d+)\})");
    int rid = -1;
    std::smatch m;
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, m, kRes)) { rid = std::stoi(m[1].str()); break; }
    auto groups = llm::SplitArgs(md[rid]);
    std::vector<std::string> cbvs;
    if (groups[2] != "null") cbvs = llm::SplitArgs(md[std::stoi(groups[2].substr(1))]);
    std::vector<std::string> list = cbvs;
    list.push_back("!" + std::to_string(nxt));
    std::string lj, gj;
    for (size_t i = 0; i < list.size(); ++i) { if (i) lj += ", "; lj += list[i]; }
    const std::vector<std::string> added = {
        "!" + std::to_string(nxt) + " = !{i32 " + std::to_string(cbvs.size()) + ", " + kDrawCb + "* undef, !\"\", i32 " +
            std::to_string(kSpace) + ", i32 0, i32 1, i32 4, null}",
        "!" + std::to_string(nxt + 1) + " = !{" + lj + "}" };
    std::string t = text;
    const std::string id = std::to_string(cbvs.size());
    for (size_t at = t.find("@CBVID@"); at != std::string::npos; at = t.find("@CBVID@", at)) t.replace(at, 7, id);
    groups[2] = "!" + std::to_string(nxt + 1);
    for (size_t i = 0; i < groups.size(); ++i) { if (i) gj += ", "; gj += groups[i]; }
    const std::string pre = "!" + std::to_string(rid) + " = !{";
    auto lines = llm::SplitLines(t);
    for (auto& l : lines)
        if (StartsWith(l, pre)) l = pre + gj + "}";
    t = Join(lines);
    while (!t.empty() && t.back() == '\n') t.pop_back();
    return t + "\n" + Join(added) + "\n";
}

bool MakeModule(const std::string& text, const llm::Function& fn, std::vector<std::string> body, bool sm66,
                std::string* result, std::string* why) {
    auto lines = llm::SplitLines(text);
    std::vector<std::string> out(lines.begin(), lines.begin() + fn.index + 1);
    while (!body.empty() && body.back().empty()) body.pop_back();
    out.insert(out.end(), body.begin(), body.end());
    out.insert(out.end(), lines.begin() + fn.endIndex, lines.end());
    const std::string have = Join(out);
    const std::string H = kHandle;
    std::vector<std::pair<std::string, std::string>> decls = {
        { "@dx.op.rawBufferLoad.i32(", std::string("declare ") + kResRet + " @dx.op.rawBufferLoad.i32(i32, " + H +
                                       ", i32, i32, i8, i32) #RQRO" },
        { "@dx.op.rawBufferStore.i32(", "declare void @dx.op.rawBufferStore.i32(i32, " + H +
                                        ", i32, i32, i32, i32, i32, i32, i8, i32) #RQNW" },
        { "@dx.op.groupId.i32(", "declare i32 @dx.op.groupId.i32(i32, i32) #RQNONE" },
        { "@dx.op.flattenedThreadIdInGroup.i32(", "declare i32 @dx.op.flattenedThreadIdInGroup.i32(i32) #RQNONE" },
        { "@dx.op.barrier(", "declare void @dx.op.barrier(i32, i32) #SPBAR" },
        // A pixel shader's parts (0.91.0).
        { "@dx.op.atomicBinOp.i32(", "declare i32 @dx.op.atomicBinOp.i32(i32, " + H +
                                     ", i32, i32, i32, i32, i32) #RQNW" },
        { "@dx.op.threadId.i32(", "declare i32 @dx.op.threadId.i32(i32, i32) #RQNONE" },
        { "@dx.op.loadInput.f32(", "declare float @dx.op.loadInput.f32(i32, i32, i32, i8, i32) #RQNONE" },
        { "@dx.op.loadInput.i32(", "declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE" },
        { "@dx.op.sampleIndex.i32(", "declare i32 @dx.op.sampleIndex.i32(i32) #RQNONE" },
        { "@dx.op.discard(", "declare void @dx.op.discard(i32, i1) #RQNW" },
        // Helper nodes (0.94.0).
        { "@dx.op.quadOp.f32(", "declare float @dx.op.quadOp.f32(i32, float, i8) #RQNW" },
        { "@dx.op.quadOp.i32(", "declare i32 @dx.op.quadOp.i32(i32, i32, i8) #RQNW" },
        // The draw's root constant (0.94.0).
        { "@dx.op.cbufferLoadLegacy.i32(", "declare %dx.types.CBufRet.i32 @dx.op.cbufferLoadLegacy.i32(i32, " + H +
                                           ", i32) #RQRO" },
    };
    if (sm66) {
        decls.push_back({ "@dx.op.createHandleFromBinding(", "declare " + H +
                          " @dx.op.createHandleFromBinding(i32, %dx.types.ResBind, i32, i1) #RQNONE" });
        decls.push_back({ "@dx.op.annotateHandle(", "declare " + H + " @dx.op.annotateHandle(i32, " + H +
                          ", %dx.types.ResourceProperties) #RQNONE" });
    } else {
        decls.push_back({ "@dx.op.createHandle(", "declare " + H + " @dx.op.createHandle(i32, i8, i32, i32, i1) #RQRO" });
    }
    std::vector<std::string> adds;
    for (const auto& kd : decls) {
        bool declared = false;
        for (const auto& l : out) if (StartsWith(l, "declare ") && l.find(kd.first) != std::string::npos) declared = true;
        if (!declared && have.find("call ") != std::string::npos && have.find(kd.first) != std::string::npos) {
            adds.push_back("");
            adds.push_back("; Function Attrs: " + AttrText(kd.second.substr(kd.second.rfind(' ') + 1)));
            adds.push_back(kd.second);
        }
    }
    out = RgDropUnusedDeclarations(out);
    const std::string fbody = Join(body);
    static const std::regex kGs(R"RX(^(@"[^"]+"|@[\w.$-]+) = .*addrspace\(3\) global)RX");
    {
        std::vector<std::string> kept;
        std::smatch m;
        for (const auto& l : out) {
            if (std::regex_search(l, m, kGs) && fbody.find(m[1].str()) == std::string::npos) continue;
            kept.push_back(l);
        }
        out = kept;
    }
    int at = -1;
    for (int k = 0; k < (int)out.size(); ++k) if (StartsWith(out[k], "declare ") || out[k] == "}") at = k;
    out.insert(out.begin() + at + 1, adds.begin(), adds.end());
    std::vector<std::pair<std::string, std::string>> tys = { { kResRet, std::string(kResRet) + " = type { i32, i32, i32, i32, i32 }" } };
    if (sm66) {
        tys.push_back({ "%dx.types.ResBind", "%dx.types.ResBind = type { i32, i32, i32, i8 }" });
        tys.push_back({ "%dx.types.ResourceProperties", "%dx.types.ResourceProperties = type { i32, i32 }" });
    }
    tys.push_back({ kRab, std::string(kRab) + " = type { i32 }" });
    const bool drawCb = have.find("%sp.cb ") != std::string::npos;   // the draw's root constant (0.94.0)
    if (drawCb) {
        tys.push_back({ "%dx.types.CBufRet.i32", "%dx.types.CBufRet.i32 = type { i32, i32, i32, i32 }" });
        tys.push_back({ kDrawCb, std::string(kDrawCb) + " = type { i32 }" });
    }
    std::vector<std::string> types;
    for (const auto& t : tys) {
        bool has = false;
        for (const auto& l : out) if (StartsWith(l, t.first + " = type")) has = true;
        if (!has) types.push_back(t.second);
    }
    static const std::regex kType(R"RX(^%[\w."<>, -]+ = type )RX");
    int lastType = -1;
    for (int k = 0; k < (int)out.size(); ++k) if (std::regex_search(out[k], kType)) lastType = k;
    out.insert(out.begin() + lastType + 1, types.begin(), types.end());
    std::string t2 = ScratchRecord(DropUnusedResources(Join(out), fbody, sm66), why);
    if (t2.empty()) return false;
    if (t2.find("%sp.cb ") != std::string::npos) t2 = DrawRecord(t2);
    if (t2.find("#SPBAR") != std::string::npos) {
        static const std::regex kAm(R"(^attributes (#\d+) = \{ noduplicate nounwind \})");
        std::string rep;
        std::smatch m;
        for (const auto& l : llm::SplitLines(t2))
            if (std::regex_search(l, m, kAm)) { rep = m[1].str(); break; }
        if (rep.empty()) {
            static const std::regex kId(R"(^attributes #(\d+) = )");
            int mx = -1, last = -1;
            auto ls = llm::SplitLines(t2);
            for (int k = 0; k < (int)ls.size(); ++k)
                if (std::regex_search(ls[k], m, kId)) { mx = (std::max)(mx, std::stoi(m[1].str())); last = k; }
            rep = "#" + std::to_string(mx + 1);
            ls.insert(ls.begin() + last + 1, "attributes " + rep + " = { noduplicate nounwind }");
            t2 = Join(ls);
        }
        for (size_t p = t2.find("#SPBAR"); p != std::string::npos; p = t2.find("#SPBAR", p))
            t2.replace(p, 6, rep);
    }
    std::string err;
    *result = ResolveAttrs(t2, &err);
    if (!err.empty()) { *why = err; return false; }
    return true;
}

}  // namespace

// A barrier, wave op or groupshared access between a query's ops but outside
// its Proceed body (0.89.0): the query's allocation and trace move down to
// just before its next op in their block, and the committed reads after its
// search ends move up to the block where it ends (E, the nearest block after
// every op that changes the query; the state is final there), which is then
// split after them. What sat between lands outside the query's region. The
// text unchanged when nothing moves. See _tighten in split.py.
std::string Tighten(const std::string& text) {
    static const int kMutate[] = { 179, 180, 181, 182, 183 };
    static const int kCommitted[] = { 184, 189, 192, 194, 200, 207, 208, 209, 210, 215 };
    auto in = [](const int* a, size_t n, int v) { return std::find(a, a + n, v) != a + n; };
    llm::Module m(text);
    const llm::Function& fn = m.functions[0];
    const auto pdom = PostDominators(fn);
    const auto dom = fn.Dominators();
    std::map<const llm::Instr*, const llm::Block*> blockOf;
    for (const auto& b : fn.blocks)
        for (const auto& i : b.instrs) blockOf[&i] = &b;
    auto pos = [](const llm::Block* b, const llm::Instr* i) { return (size_t)(i - &b->instrs[0]); };
    std::set<int> drop;
    std::map<int, std::vector<std::string>> before;
    std::map<int, std::string> after;
    struct Cut { std::string E; int at; size_t n; };
    std::vector<Cut> cuts;
    for (const auto& ab : fn.blocks)
        for (const auto& al : ab.instrs) {
            if (al.DxOp() != 178) continue;
            const std::string h = al.result;
            std::vector<const llm::Instr*> ops;
            for (const auto& b : fn.blocks)
                for (const auto& i : b.instrs) {
                    const int op = i.DxOp();
                    if (op < 178 || op >= 216) continue;
                    if (&i == &al) { ops.push_back(&i); continue; }
                    if (i.args.size() > 1) {
                        std::string a = i.args[1];
                        while (!a.empty() && a.back() == ' ') a.pop_back();
                        if (a.size() > h.size() && a.compare(a.size() - h.size() - 1, h.size() + 1, " " + h) == 0)
                            ops.push_back(&i);
                    }
                }
            auto isOp = [&](const llm::Instr* i) { return std::find(ops.begin(), ops.end(), i) != ops.end(); };
            // The allocation and the trace, down to the query's next op in their block.
            for (const auto* t : ops) {
                if (t->DxOp() != 179) continue;
                const llm::Block* b = blockOf[t];
                const size_t k = pos(b, t);
                const llm::Instr* nxt = nullptr;
                for (size_t j = k + 1; j < b->instrs.size(); ++j)
                    if (isOp(&b->instrs[j])) { nxt = &b->instrs[j]; break; }
                if (!nxt || pos(b, nxt) == k + 1) continue;
                drop.insert(t->index);
                before[nxt->index].push_back(t->line);
                if (blockOf[&al] == b && pos(b, &al) < k && !drop.count(al.index)) {
                    drop.insert(al.index);
                    before[nxt->index].insert(before[nxt->index].begin(), al.line);
                }
            }
            // An allocation with nothing of its query after it in its block
            // (0.90.0: a stepped query's search, allocated in the entry): down
            // to just before the query's first trace, which its block dominates.
            {
                const llm::Block* ab2 = blockOf[&al];
                bool after = false;
                for (size_t j = pos(ab2, &al) + 1; j < ab2->instrs.size(); ++j)
                    if (isOp(&ab2->instrs[j])) after = true;
                const llm::Instr* tr = nullptr;
                for (const auto* i : ops) if (i->DxOp() == 179) { tr = i; break; }
                if (!drop.count(al.index) && !after && tr && dom.at(blockOf[tr]->label).count(ab2->label)) {
                    drop.insert(al.index);
                    before[tr->index].insert(before[tr->index].begin(), al.line);
                }
            }
            // The committed reads after the search, up to where it ends.
            std::set<std::string> mut;
            for (const auto* i : ops) if (in(kMutate, 5, i->DxOp())) mut.insert(blockOf[i]->label);
            if (mut.empty()) continue;
            std::set<std::string> cands = pdom.at(*mut.begin());
            for (const auto& l : mut) {
                std::set<std::string> keep;
                for (const auto& c : cands) if (pdom.at(l).count(c)) keep.insert(c);
                cands = keep;
            }
            for (const auto& l : mut) cands.erase(l);
            std::string E;
            for (const auto& c : cands) {
                bool all = true;
                for (const auto& o : cands) if (!(o == c || pdom.at(c).count(o))) all = false;
                if (all) E = c;
            }
            if (E.empty()) continue;
            const auto fromE = Reach(fn, E, nullptr);
            bool again = false;
            for (const auto& l : mut) if (fromE.count(l)) again = true;
            if (again) continue;
            const llm::Block* Eb = fn.FindBlock(E);
            std::vector<const llm::Instr*> reads;
            for (const auto* i : ops) {
                const int op = i->DxOp();
                if (in(kMutate, 5, op) || op == 178 || !dom.at(blockOf[i]->label).count(E) || !in(kCommitted, 10, op))
                    continue;
                bool constArgs = true;
                for (size_t a = 2; a < i->args.size(); ++a) if (i->args[a].find('%') != std::string::npos) constArgs = false;
                if (constArgs) reads.push_back(i);
            }
            if (reads.empty()) continue;
            const llm::Instr* first = nullptr;
            for (const auto& i : Eb->instrs) if (!i.isPhi) { first = &i; break; }
            for (const auto* r : reads) {
                if (r == first) continue;
                drop.insert(r->index);
                before[first->index].push_back(r->line);
            }
            // E split after them: what follows starts a block of its own.
            for (const auto& i : Eb->instrs)
                if (!i.isPhi && std::find(reads.begin(), reads.end(), &i) == reads.end()) {
                    cuts.push_back({ E, i.index, cuts.size() });
                    break;
                }
        }
    if (drop.empty() && cuts.empty()) return text;
    for (const auto& c : cuts) {
        const std::string lab = "sp.t" + std::to_string(c.n);
        for (const auto& l : { std::string("  br label %") + lab, std::string(), lab + ":" }) before[c.at].push_back(l);
        std::string esc;
        for (char ch : c.E) { if (std::strchr(".$\\^*+?()[]{}|", ch)) esc += '\\'; esc += ch; }
        const std::regex pat("(,\\s*)" + esc + "(\\s*\\])");
        for (const auto& s : fn.FindBlock(c.E)->Successors())
            for (const auto& i : fn.FindBlock(s)->instrs)
                if (i.isPhi) {
                    const std::string cur = after.count(i.index) ? after[i.index] : i.line;
                    after[i.index] = std::regex_replace(cur, pat, "$1%" + lab + "$2");
                }
    }
    std::vector<std::string> out;
    for (size_t k = 0; k < m.lines.size(); ++k) {
        auto bt = before.find((int)k);
        if (bt != before.end()) out.insert(out.end(), bt->second.begin(), bt->second.end());
        if (drop.count((int)k)) continue;
        auto at = after.find((int)k);
        out.push_back(at != after.end() ? at->second : m.lines[k]);
    }
    return Join(out);
}

// split.py's _end_region (0.95.0): every query op in one block, that block
// split after its last query op, so the region ends there (DXC puts a loop's
// query in its header, which branches out of the loop). Tried only where the
// split would refuse; the text unchanged when it does not apply.
std::string EndRegion(const std::string& text) {
    if (text.find("sp.qe:") != std::string::npos) return text;
    llm::Module m(text);
    if (m.functions.empty()) return text;
    const llm::Function& fn = m.functions[0];
    const llm::Block* b = nullptr;
    int nb = 0;
    for (const auto& x : fn.blocks)
        for (const auto& i : x.instrs)
            if (QueryOp(i.DxOp())) { if (b != &x) { b = &x; ++nb; } break; }
    if (nb != 1) return text;
    size_t last = 0;
    for (size_t k = 0; k < b->instrs.size(); ++k) if (QueryOp(b->instrs[k].DxOp())) last = k;
    if (last + 1 >= b->instrs.size()) return text;
    std::map<int, std::vector<std::string>> before;
    std::map<int, std::string> after;
    before[b->instrs[last + 1].index] = { "  br label %sp.qe", "", "sp.qe:" };
    std::string esc;
    for (char ch : b->label) { if (std::strchr(".$\\^*+?()[]{}|", ch)) esc += '\\'; esc += ch; }
    const std::regex pat("(,\\s*)" + esc + "(\\s*\\])");
    for (const auto& s : b->Successors())
        for (const auto& i : fn.FindBlock(s)->instrs)
            if (i.isPhi) {
                const std::string cur = after.count(i.index) ? after[i.index] : i.line;
                after[i.index] = std::regex_replace(cur, pat, "$1%sp.qe$2");
            }
    std::vector<std::string> out;
    for (size_t k = 0; k < m.lines.size(); ++k) {
        auto bt = before.find((int)k);
        if (bt != before.end()) out.insert(out.end(), bt->second.begin(), bt->second.end());
        auto at = after.find((int)k);
        out.push_back(at != after.end() ? at->second : m.lines[k]);
    }
    return Join(out);
}

SplitResult SplitAtQueryImpl(const std::string& text, bool tightened, int vsRows, bool gsMode, bool tess);

namespace {
// split.py's _mesh, _ms_as_cs and _cs_as_ms (0.104.0): a mesh shader split as
// the compute shader it is, part B a mesh shader again.
struct MeshBack { std::string sig, meshRef, ntRef, view; };
bool MeshModule(const std::string& text);
bool MsAsCs(const std::string& text, std::string* out, MeshBack* back, std::string* why);
bool CsAsMs(const std::string& text, const MeshBack& back, std::string* out, std::string* why);
bool SinkMeshOps(const std::string& text, std::string* out, std::string* why);
// split.py's _amp, _as_as_cs and _cs_as_as (0.110.0).
struct AmpBack { std::string ampRef, ntRef; };
bool AmpModule(const std::string& text);
bool AsAsCs(const std::string& text, std::string* out, AmpBack* back, std::string* why);
bool CsAsAs(const std::string& text, const AmpBack& back, std::string* out, std::string* why);
}  // namespace

SplitResult SplitAtQuery(const std::string& text, int vsRows, bool gsMode, bool tess) {
    if (AmpModule(text)) {
        // An amplification shader (0.110.0): split as the compute shader it
        // is, B the amplification shader again.
        SplitResult r;
        std::string cs;
        AmpBack back;
        if (!AsAsCs(text, &cs, &back, &r.error)) return r;
        r = SplitAtQueryImpl(cs, false, vsRows, gsMode, tess);
        if (!r.ok) return r;
        static const std::regex kDm(R"RX(@dx\.op\.[\w.]+\(i32 173,)RX");
        if (r.loops) {
            // Its query in a loop (0.111.0): A, Q and B in rounds, part F the
            // amplification shader.
            for (const std::string* part : { &r.a, &r.q, &r.b })
                if (std::regex_search(*part, kDm)) {
                    SplitResult f;
                    f.error = "an amplification shader's DispatchMesh inside its query region, which runs in compute";
                    return f;
                }
            if (r.f.empty()) {
                SplitResult f;
                f.error = "an amplification shader with its query in a loop and no DispatchMesh";
                return f;
            }
            std::string ff;
            if (!CsAsAs(r.f, back, &ff, &r.error)) {
                r.ok = false;
                return r;
            }
            r.f = ff;
            r.mesh = true;
            r.amp = true;
            return r;
        }
        for (const std::string* part : { &r.a, &r.q })
            if (std::regex_search(*part, kDm)) {
                SplitResult f;
                f.error = "an amplification shader's DispatchMesh before its query";
                return f;
            }
        std::string b;
        if (!CsAsAs(r.b, back, &b, &r.error)) {
            r.ok = false;
            return r;
        }
        r.b = b;
        r.mesh = true;
        r.amp = true;
        return r;
    }
    if (!MeshModule(text)) return SplitAtQueryImpl(text, false, vsRows, gsMode, tess);
    // A mesh shader (0.104.0): split as the compute shader it is, A and Q
    // compute shaders over the same groups, B the mesh shader again.
    SplitResult r;
    std::string cs;
    MeshBack back;
    if (!MsAsCs(text, &cs, &back, &r.error)) return r;
    std::string sunk;
    if (!SinkMeshOps(cs, &sunk, &r.error)) return r;
    r = SplitAtQueryImpl(sunk, false, vsRows, gsMode, tess);
    if (!r.ok) return r;
    static const std::regex kOp(R"RX(@dx\.op\.[\w.]+\(i32 (\d+))RX");
    std::string ptype;
    bool fed = AsFedMeshPayload(cs, &ptype);
    if (!fed) {
        // A payload it declares and never reads (0.116.0): behind an
        // amplification shader all the same.
        const unsigned pb = AsFedDeclaredPayload(text);
        if (pb) {
            fed = true;
            ptype = kUnreadPay;
            for (std::string* t : { &r.a, &r.q, &r.b }) {
                std::string o;
                if (!AsFedWithUnread(*t, pb, &o, &r.error)) {
                    r.ok = false;
                    return r;
                }
                *t = o;
            }
            if (!r.f.empty()) {
                std::string o;
                if (!AsFedWithUnread(r.f, pb, &o, &r.error)) {
                    r.ok = false;
                    return r;
                }
                r.f = o;
            }
        }
    }
    if (r.loops) {
        // The query in a loop (0.106.0): A, Q and B compute shaders run in
        // rounds, logging every mesh op; part F, the mesh shader, writes them
        // once every thread has left the loop.
        for (const std::string* part : { &r.a, &r.q, &r.b })
            for (std::sregex_iterator it(part->begin(), part->end(), kOp), e; it != e; ++it) {
                const int op = std::stoi((*it)[1].str());
                if (op >= 168 && op <= 172 && !(fed && op == 170)) {
                    SplitResult f;
                    f.error = "a mesh shader op inside its query region, which runs in compute (dx.op " +
                              (*it)[1].str() + ")";
                    return f;
                }
            }
        if (r.f.empty()) {
            SplitResult f;
            f.error = "a mesh shader with its query in a loop writing no output";
            return f;
        }
        std::string ff;
        if (!CsAsMs(r.f, back, &ff, &r.error)) {
            r.ok = false;
            return r;
        }
        r.f = ff;
        r.mesh = true;
        if (fed) {
            // Behind an amplification shader (0.115.0): A, Q and B, all
            // compute, over the draw's mesh groups in A's rounded-up grid, each
            // leaving past N; part F finds its group from the key.
            const unsigned NT = r.threads[0] * r.threads[1] * r.threads[2];
            std::string a, q, b, f2;
            if (!AsFedCompute(r.a, ptype, r.K, NT, r.G, true, &a, &r.error) ||
                !AsFedCompute(r.q, ptype, r.K, NT, r.G, true, &q, &r.error) ||
                !AsFedCompute(r.b, ptype, r.K, NT, r.G, true, &b, &r.error) ||
                !AsFedMesh(r.f, ptype, &f2, &r.payBytes, &r.error)) {
                r.ok = false;
                return r;
            }
            r.a = a;
            r.q = q;
            r.b = b;
            r.f = f2;
            r.asFed = true;
        }
        return r;
    }
    for (const std::string* part : { &r.a, &r.q })
        for (std::sregex_iterator it(part->begin(), part->end(), kOp), e; it != e; ++it) {
            const int op = std::stoi((*it)[1].str());
            if (op >= 168 && op <= 172 && !(fed && op == 170)) {
                SplitResult f;
                f.error = "a mesh shader op before its query (dx.op " + (*it)[1].str() +
                          "): the next part of plan step 6";
                return f;
            }
        }
    std::string b;
    if (!CsAsMs(r.b, back, &b, &r.error)) {
        r.ok = false;
        return r;
    }
    r.b = b;
    r.mesh = true;
    if (fed) {
        // Behind an amplification shader (0.113.0): A and Q over the draw's
        // mesh groups, their group ids and payload from the tables the shim
        // writes at submit; B finds its group from the key the shim's
        // amplification shader puts after the payload.
        const unsigned NT = r.threads[0] * r.threads[1] * r.threads[2];
        std::string a, q, b2;
        if (!AsFedCompute(r.a, ptype, r.K, NT, r.G, true, &a, &r.error) ||
            !AsFedCompute(r.q, ptype, r.K, NT, r.G, false, &q, &r.error) ||
            !AsFedMesh(r.b, ptype, &b2, &r.payBytes, &r.error)) {
            r.ok = false;
            return r;
        }
        r.a = a;
        r.q = q;
        r.b = b2;
        r.asFed = true;
    }
    return r;
}

namespace {

bool Vertex(const std::string& text) {
    static const std::regex k(R"RX(^!\d+ = !\{!"vs", i32 \d+, i32 \d+\})RX");
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, k)) return true;
    return false;
}

bool Pixel(const std::string& text) {
    static const std::regex k(R"RX(^!\d+ = !\{!"ps", i32 \d+, i32 \d+\})RX");
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, k)) return true;
    return false;
}

// The dx.op functions the module declares readnone.
std::set<std::string> Readnone(const std::string& text) {
    static const std::regex kAttr(R"RX(^attributes (#\d+) = \{ (.*) \})RX");
    static const std::regex kDecl(R"RX(^declare [^@]*@(dx\.op\.[\w.]+)\([^)]*\) (#\d+))RX");
    std::map<std::string, std::string> groups;
    std::set<std::string> out;
    std::smatch m;
    const auto lines = llm::SplitLines(text);
    for (const auto& l : lines)
        if (std::regex_search(l, m, kAttr) && !groups.count(m[1].str())) groups[m[1].str()] = m[2].str();
    for (const auto& l : lines)
        if (std::regex_search(l, m, kDecl)) {
            auto it = groups.find(m[2].str());
            if (it != groups.end() && it->second.find("readnone") != std::string::npos) out.insert(m[1].str());
        }
    return out;
}

std::string RStripNl(std::string s) {
    while (!s.empty() && s.back() == '\n') s.pop_back();
    return s;
}

std::string Field2(const std::string& f) { return f.substr(f.find(' ') + 1); }

int EntryId(const std::string& text) {
    static const std::regex kEp(R"(^!dx\.entryPoints = !\{!(\d+)\})");
    std::smatch m;
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, m, kEp)) return std::stoi(m[1].str());
    return -1;
}

// Metadata node `nid` given a new body, in place: a node left behind naming
// the function would name one a later pass renames.
std::string SetNode(const std::string& text, int nid, const std::string& body) {
    const std::string pre = "!" + std::to_string(nid) + " = ";
    auto lines = llm::SplitLines(text);
    for (auto& l : lines)
        if (StartsWith(l, pre)) l = pre + "!{" + body + "}";
    return Join(lines);
}

bool MeshModule(const std::string& text) {
    static const std::regex k(R"RX(^!\d+ = !\{!"ms", i32 \d+, i32 \d+\})RX");
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, k)) return true;
    return false;
}

std::string JoinComma(const std::vector<std::string>& v) {
    std::string o;
    for (size_t i = 0; i < v.size(); ++i) o += (i ? ", " : "") + v[i];
    return o;
}

bool MsAsCs(const std::string& text0, std::string* out, MeshBack* back, std::string* why) {
    std::string text = text0;
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry.size() < 5 || entry[4] == "null") { *why = "a mesh shader with no properties"; return false; }
    const int pid = std::stoi(entry[4].substr(1));
    const auto props = llm::SplitArgs(md[pid]);
    size_t k = props.size();
    for (size_t j = 0; j + 1 < props.size(); j += 2)
        if (props[j] == "i32 9") { k = j; break; }
    if (k == props.size()) { *why = "a mesh shader with no mesh state"; return false; }
    back->meshRef = props[k + 1];
    back->ntRef = llm::SplitArgs(md[std::stoi(back->meshRef.substr(1))])[0];
    std::vector<std::string> p2(props.begin(), props.begin() + k);
    p2.push_back("i32 4");
    p2.push_back(back->ntRef);
    p2.insert(p2.end(), props.begin() + k + 2, props.end());
    text = SetNode(text, pid, JoinComma(p2));
    std::vector<std::string> e2(entry.begin(), entry.begin() + 2);
    e2.push_back("null");
    e2.insert(e2.end(), entry.begin() + 3, entry.end());
    text = SetNode(text, ep, JoinComma(e2));
    back->sig = entry[2];
    std::vector<std::string> keep;
    for (const auto& l : llm::SplitLines(text)) {
        if (StartsWith(l, "!dx.viewIdState = ")) {
            if (back->view.empty()) back->view = l;
            continue;
        }
        keep.push_back(l);
    }
    text = Join(keep);
    static const std::regex kSm(R"RX(^(!\d+ = !\{!)"ms"(, i32 \d+, i32 \d+\}))RX");
    std::vector<std::string> o;
    for (const auto& l : llm::SplitLines(text)) o.push_back(std::regex_replace(l, kSm, "$1\"cs\"$2"));
    *out = Join(o);
    return true;
}

bool AmpModule(const std::string& text) {
    static const std::regex k(R"RX(^!\d+ = !\{!"as", i32 \d+, i32 \d+\})RX");
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, k)) return true;
    return false;
}

bool AsAsCs(const std::string& text0, std::string* out, AmpBack* back, std::string* why) {
    std::string text = text0;
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry.size() < 5 || entry[4] == "null") { *why = "an amplification shader with no properties"; return false; }
    const int pid = std::stoi(entry[4].substr(1));
    const auto props = llm::SplitArgs(md[pid]);
    size_t k = props.size();
    for (size_t j = 0; j + 1 < props.size(); j += 2)
        if (props[j] == "i32 10") { k = j; break; }
    if (k == props.size()) { *why = "an amplification shader with no amplification state"; return false; }
    back->ampRef = props[k + 1];
    back->ntRef = llm::SplitArgs(md[std::stoi(back->ampRef.substr(1))])[0];
    std::vector<std::string> p2(props.begin(), props.begin() + k);
    p2.push_back("i32 4");
    p2.push_back(back->ntRef);
    p2.insert(p2.end(), props.begin() + k + 2, props.end());
    text = SetNode(text, pid, JoinComma(p2));
    static const std::regex kSm(R"RX(^(!\d+ = !\{!)"as"(, i32 \d+, i32 \d+\}))RX");
    std::vector<std::string> o;
    for (const auto& l : llm::SplitLines(text)) o.push_back(std::regex_replace(l, kSm, "$1\"cs\"$2"));
    *out = Join(o);
    return true;
}

bool CsAsAs(const std::string& text0, const AmpBack& back, std::string* out, std::string* why) {
    std::string text = text0;
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    const int pid = std::stoi(entry[4].substr(1));
    const auto props = llm::SplitArgs(md[pid]);
    size_t k = props.size();
    for (size_t j = 0; j + 1 < props.size(); j += 2)
        if (props[j] == "i32 4" && props[j + 1] == back.ntRef) { k = j; break; }
    if (k == props.size()) {
        *why = "the amplification shader's part after its query lost its numthreads";
        return false;
    }
    std::vector<std::string> p2(props.begin(), props.begin() + k);
    p2.push_back("i32 10");
    p2.push_back(back.ampRef);
    p2.insert(p2.end(), props.begin() + k + 2, props.end());
    text = SetNode(text, pid, JoinComma(p2));
    // Every thread runs DispatchMesh, so B's path for a thread that left
    // before the query never runs: an exit DispatchMesh would not dominate.
    const std::string dead = "br i1 %sp.alc, label %sp.bgo, label %sp.bret\n\nsp.bret:\n  ret void\n";
    for (size_t at = text.find(dead); at != std::string::npos; at = text.find(dead, at))
        text.replace(at, dead.size(), "br label %sp.bgo\n");
    static const std::regex kSm(R"RX(^(!\d+ = !\{!)"cs"(, i32 \d+, i32 \d+\}))RX");
    std::vector<std::string> o;
    for (const auto& l : llm::SplitLines(text)) o.push_back(std::regex_replace(l, kSm, "$1\"as\"$2"));
    *out = Join(o);
    return true;
}

bool CsAsMs(const std::string& text0, const MeshBack& back, std::string* out, std::string* why) {
    std::string text = text0;
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    const int pid = std::stoi(entry[4].substr(1));
    const auto props = llm::SplitArgs(md[pid]);
    size_t k = props.size();
    for (size_t j = 0; j + 1 < props.size(); j += 2)
        if (props[j] == "i32 4" && props[j + 1] == back.ntRef) { k = j; break; }
    if (k == props.size()) { *why = "the mesh shader's part after its query lost its numthreads"; return false; }
    std::vector<std::string> p2(props.begin(), props.begin() + k);
    p2.push_back("i32 9");
    p2.push_back(back.meshRef);
    p2.insert(p2.end(), props.begin() + k + 2, props.end());
    text = SetNode(text, pid, JoinComma(p2));
    std::vector<std::string> e2(entry.begin(), entry.begin() + 2);
    e2.push_back(back.sig);
    e2.insert(e2.end(), entry.begin() + 3, entry.end());
    text = SetNode(text, ep, JoinComma(e2));
    static const std::regex kSm(R"RX(^(!\d+ = !\{!)"cs"(, i32 \d+, i32 \d+\}))RX");
    std::vector<std::string> o;
    for (const auto& l : llm::SplitLines(text)) {
        if (!back.view.empty() && StartsWith(l, "!dx.entryPoints = ")) o.push_back(back.view);
        o.push_back(std::regex_replace(l, kSm, "$1\"ms\"$2"));
    }
    *out = Join(o);
    return true;
}

// split.py's _sink_mesh_ops (0.104.0, 0.105.0): a mesh shader's ops before
// its query's exit P moved to P, an if-then arm's under a flag.
bool SinkMeshOps(const std::string& text, std::string* out, std::string* why) {
    *out = text;
    llm::Module m(text);
    if (m.functions.empty()) return true;
    const llm::Function& fn = m.functions[0];
    std::vector<std::string> qblocks;
    const llm::Block* S = nullptr;
    for (const auto& b : fn.blocks)
        for (const auto& i : b.instrs)
            if (QueryOp(i.DxOp())) {
                if (!S) S = &b;
                if (std::find(qblocks.begin(), qblocks.end(), b.label) == qblocks.end()) qblocks.push_back(b.label);
            }
    if (!S) return true;
    auto pdom = PostDominators(fn);
    std::set<std::string> cands = pdom[qblocks[0]];
    for (const auto& l : qblocks) {
        std::set<std::string> x;
        for (const auto& c : cands) if (pdom[l].count(c)) x.insert(c);
        cands = x;
    }
    for (const auto& l : qblocks) cands.erase(l);
    std::string P;
    bool found = false;
    for (const auto& c : cands) {
        bool all = true;
        for (const auto& o : cands) if (!(o == c || pdom[c].count(o))) all = false;
        if (all) { P = c; found = true; }
    }
    if (!found) return true;   // the split refuses it by name
    const std::set<std::string> after = Reach(fn, P, nullptr);
    if (after.count(S->label)) return true;   // the query in a loop (0.106.0): logged for part F instead
    auto dom = fn.Dominators();
    auto preds = fn.Preds();
    struct Cond { const llm::Block* y; std::string b0, j; std::set<std::string> arm; };
    std::vector<std::pair<int, std::unique_ptr<Cond>>> plan;
    for (const auto& b : fn.blocks) {
        if (after.count(b.label)) continue;
        for (const auto& i : b.instrs) {
            const int op = i.DxOp();
            if (op != 168 && op != 169 && op != 171 && op != 172) continue;
            if (dom[P].count(b.label) && pdom[b.label].count(P)) {
                plan.emplace_back(i.index, nullptr);
                continue;
            }
            if (op == 168) {
                *why = "a mesh shader's SetMeshOutputCounts on a path its query's exit is not on";
                return false;
            }
            // The arm of an if-then holding it (split.py's _sink_mesh_ops).
            std::unique_ptr<Cond> cond;
            for (const auto& e : fn.blocks) {
                const std::string E = e.label;
                if (!dom[b.label].count(E) || preds[E].size() != 1) continue;
                const std::string B0 = preds[E][0];
                const llm::Block* b0 = fn.FindBlock(B0);
                if (!b0) continue;
                const auto s0 = b0->Successors();
                if (s0.size() != 2 || (s0[0] != E && s0[1] != E)) continue;
                const std::string J = s0[0] == E ? s0[1] : s0[0];
                const auto& pj = preds[J];
                if (J == E || pj.size() != 2 || (pj[0] != B0 && pj[1] != B0)) continue;
                const std::string Y = pj[0] == B0 ? pj[1] : pj[0];
                const std::set<std::string> arm = Reach(fn, E, &J);
                bool inArm = true;
                for (const auto& l : arm) if (!dom[l].count(E)) inArm = false;
                if (!arm.count(Y) || !inArm || (b.label != E && Reach(fn, E, &b.label).count(J)) ||
                    !dom[P].count(J) || !pdom[J].count(P))
                    continue;
                cond.reset(new Cond{ fn.FindBlock(Y), B0, J, arm });
                break;
            }
            if (!cond) {
                *why = "a mesh output before its query on a path its exit is not on (the next part of plan step 6)";
                return false;
            }
            plan.emplace_back(i.index, std::move(cond));
        }
    }
    if (plan.empty()) return true;
    std::sort(plan.begin(), plan.end(), [](const std::pair<int, std::unique_ptr<Cond>>& x,
                                           const std::pair<int, std::unique_ptr<Cond>>& y) { return x.first < y.first; });
    std::vector<std::string> lines;
    for (size_t at = 0;;) {
        const size_t nl = text.find('\n', at);
        lines.push_back(text.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    bool entryLabel = false;
    auto lab = [](const std::string& l) { return l.empty() ? std::string("%bb0") : l; };
    auto atBlock = [&](const std::string& label) {
        const llm::Block* blk = fn.FindBlock(label);
        int at = blk->index >= 0 ? blk->index : fn.index;
        for (const auto& i : blk->instrs)
            if (i.isPhi) at = (std::max)(at, i.index);
        return at;
    };
    std::map<int, std::vector<std::string>> insert;
    std::set<int> del;
    std::vector<std::string> chain;
    int k = 0;
    static const std::regex kCall(R"RX(^(\s*call void @[\w.$]+\()(.*?)(\)(?:\s*;.*)?)$)RX");
    for (const auto& e : plan) {
        const std::string line = lines[(size_t)e.first];
        del.insert(e.first);
        if (!e.second) {
            chain.push_back(line);
            continue;
        }
        const Cond& c = *e.second;
        if (c.b0.empty()) {
            if (fn.FindBlock("%bb0")) {
                *why = "a mesh output before its query behind an entry block it cannot name";
                return false;
            }
            entryLabel = true;
        }
        std::smatch call;
        if (!std::regex_match(line, call, kCall)) {
            *why = "a mesh output of a shape the move does not know";
            return false;
        }
        std::set<std::string> defs;
        for (const auto& l : c.arm)
            for (const auto& i : fn.FindBlock(l)->instrs) if (!i.result.empty()) defs.insert(i.result);
        const std::string ks = std::to_string(k);
        std::vector<std::string> phis = { "  %sp.mf" + ks + " = phi i1 [ true, " + lab(c.y->label) + " ], [ false, " +
                                          lab(c.b0) + " ]" };
        std::vector<std::string> nw;
        const auto args = llm::SplitArgs(call[2].str());
        for (size_t j = 0; j < args.size(); ++j) {
            const size_t sp = args[j].rfind(' ');
            const std::string ty = args[j].substr(0, sp), v = args[j].substr(sp + 1);
            if (defs.count(v)) {
                const std::string name = "%sp.mv" + ks + "." + std::to_string(j);
                phis.push_back("  " + name + " = phi " + ty + " [ " + v + ", " + lab(c.y->label) + " ], [ undef, " +
                               lab(c.b0) + " ]");
                nw.push_back(ty + " " + name);
            } else {
                nw.push_back(args[j]);
            }
        }
        auto& ins = insert[atBlock(c.j)];
        ins.insert(ins.end(), phis.begin(), phis.end());
        std::string joined;
        for (size_t j = 0; j < nw.size(); ++j) joined += (j ? ", " : "") + nw[j];
        for (const std::string& l : { "  br i1 %sp.mf" + ks + ", label %sp.mr" + ks + ", label %sp.mj" + ks,
                                      std::string(), "sp.mr" + ks + ":", call[1].str() + joined + call[3].str(),
                                      "  br label %sp.mj" + ks, std::string(), "sp.mj" + ks + ":" })
            chain.push_back(l);
        ++k;
    }
    auto& insP = insert[atBlock(P)];
    insP.insert(insP.end(), chain.begin(), chain.end());
    std::set<int> renamed;
    std::string last;
    if (k) {
        last = "%sp.mj" + std::to_string(k - 1);
        for (const auto& sname : fn.FindBlock(P)->Successors()) {
            const llm::Block* blk = fn.FindBlock(sname);
            renamed.insert(blk->index);
            for (const auto& i : blk->instrs) if (i.isPhi) renamed.insert(i.index);
        }
    }
    std::string pe;
    for (char ch : P) {
        if (ch == '.') pe += "\\.";
        else pe += ch;
    }
    const std::regex inPreds(pe + "(?![\\w.])"), inPhi(", " + pe + " \\]");
    std::vector<std::string> o;
    for (size_t n = 0; n < lines.size(); ++n) {
        std::string l = lines[n];
        if (!del.count((int)n)) {
            if (renamed.count((int)n)) {
                const size_t sc = l.find(';');
                std::string head = sc == std::string::npos ? l : l.substr(0, sc);
                while (!head.empty() && (head.back() == ' ' || head.back() == '\t')) head.pop_back();
                if (sc != std::string::npos && !head.empty() && head.back() == ':')
                    l = l.substr(0, sc) + ";" + std::regex_replace(l.substr(sc + 1), inPreds, last);
                else
                    l = std::regex_replace(l, inPhi, ", " + last + " ]");
            }
            o.push_back(l);
        }
        if ((int)n == fn.index && entryLabel) o.push_back("bb0:");
        auto it = insert.find((int)n);
        if (it != insert.end()) o.insert(o.end(), it->second.begin(), it->second.end());
    }
    std::string res;
    for (size_t i = 0; i < o.size(); ++i) {
        if (i) res += '\n';
        res += o[i];
    }
    *out = res;
    return true;
}

const char* const kInstanceSemantic = "DXR_TIER11_INSTANCE";

std::string JoinArgs(const std::vector<std::string>& v) {
    std::string o;
    for (size_t i = 0; i < v.size(); ++i) { if (i) o += ", "; o += v[i]; }
    return o;
}

// The rows a signature's packed elements take.
int SigRows(std::map<int, std::string>& md, const std::vector<std::string>& elems) {
    int row = 0;
    for (const auto& e : elems) {
        const auto f = llm::SplitArgs(md[std::stoi(e.substr(1))]);
        const int start = std::stoi(Field2(f[8]));
        if (start >= 0) row = (std::max)(row, start + std::stoi(Field2(f[6])));
    }
    return row;
}

// A pixel shader's key inputs (0.91.0): SV_Position's element, SV_PrimitiveID's
// (added when the shader does not read it), the instance's (0.92.0, written by
// the vertex shader InstanceVs rewrites), per sample; both added in the first
// row past the pixel shader's inputs and the vertex shader's outputs, instance
// then primitive, as DXC packs them. split.py's _ps_prepare.
// split.py's _ps_prepare_gs (0.98.0): behind a geometry shader the key is its
// DXR_TIER11_KEY, added past the pixel shader's inputs and the geometry
// shader's outputs (`gsRows`); SV_PrimitiveID is not added.
bool PsPrepareGs(std::string& text, int gsRows, int* pos, int* key, int* row, bool* perSample, std::string* why,
                 bool tess = false, int* keya = nullptr, int* keyb = nullptr) {
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") { *why = "a pixel shader with no signature"; return false; }
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    std::vector<std::string> ins;
    if (sig[0] != "null") ins = llm::SplitArgs(md[std::stoi(sig[0].substr(1))]);
    *pos = *key = -1;
    *perSample = text.find("dx.op.sampleIndex") != std::string::npos ||
                 text.find("dx.op.evalSampleIndex") != std::string::npos;
    const std::string keyName = std::string("!\"") + "DXR_TIER11_KEY" + "\"";
    for (const auto& e : ins) {
        const auto f = llm::SplitArgs(md[std::stoi(e.substr(1))]);
        if (f[1] == "!\"SV_Position\"") *pos = std::stoi(Field2(f[0]));
        if (f[1] == keyName) { *key = std::stoi(Field2(f[0])); *row = std::stoi(Field2(f[8])); }
        if (keya && f[1] == "!\"DXR_TIER11_KEYA\"") *keya = std::stoi(Field2(f[0]));
        if (keyb && f[1] == "!\"DXR_TIER11_KEYB\"") *keyb = std::stoi(Field2(f[0]));
        const std::string interp = Field2(f[5]);
        if (interp == "6" || interp == "7") *perSample = true;
    }
    if (*pos < 0) { *why = "a pixel shader that does not read SV_Position"; return false; }
    if (*key < 0) {
        const int r = (std::max)(SigRows(md, ins), gsRows);
        if (r > (tess ? 29 : 31)) { *why = "a pixel shader whose stages pass 32 rows already"; return false; }
        *row = r;
        const int nxt = md.rbegin()->first + 1;
        auto n = [](int v) { return "!" + std::to_string(v); };
        *key = (int)ins.size();
        std::vector<std::string> names = { "DXR_TIER11_KEY" };
        if (tess) { names.push_back("DXR_TIER11_KEYA"); names.push_back("DXR_TIER11_KEYB"); }
        std::vector<std::string> add = { n(nxt) + " = !{i32 0}", n(nxt + 1) + " = !{i32 3, i32 7}" };
        std::vector<std::string> in2 = ins;
        for (size_t k = 0; k < names.size(); ++k) {
            add.push_back(n(nxt + 2 + (int)k) + " = !{i32 " + std::to_string(*key + (int)k) + ", !\"" + names[k] +
                          "\", i8 5, i8 0, " + n(nxt) + ", i8 1, i32 1, i8 3, i32 " + std::to_string(r + (int)k) +
                          ", i8 0, " + n(nxt + 1) + "}");
            in2.push_back(n(nxt + 2 + (int)k));
        }
        if (tess) { *keya = *key + 1; *keyb = *key + 2; }
        const int m = nxt + 2 + (int)names.size();
        std::vector<std::string> sig2 = { n(m) };
        sig2.insert(sig2.end(), sig.begin() + 1, sig.end());
        add.push_back(n(m) + " = !{" + JoinArgs(in2) + "}");
        add.push_back(n(m + 1) + " = !{" + JoinArgs(sig2) + "}");
        std::vector<std::string> entry2(entry.begin(), entry.begin() + 2);
        entry2.push_back(n(m + 1));
        entry2.insert(entry2.end(), entry.begin() + 3, entry.end());
        text = RStripNl(SetNode(text, ep, JoinArgs(entry2))) + "\n" + Join(add) + "\n";
    }
    return true;
}

// split.py's _vs_prepare (plan step 6 c): a vertex shader's key inputs,
// SV_VertexID and SV_InstanceID, added past its inputs when it does not read
// them; its view-id state dropped (stale, and optional).
bool VsPrepare(std::string& text, int* vid, int* iid, std::string* why) {
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") { *why = "a vertex shader with no signature"; return false; }
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    std::vector<std::string> ins;
    if (sig[0] != "null") ins = llm::SplitArgs(md[std::stoi(sig[0].substr(1))]);
    *vid = *iid = -1;
    for (const auto& e : ins) {
        const auto f = llm::SplitArgs(md[std::stoi(e.substr(1))]);
        if (f[3] == "i8 1") *vid = std::stoi(Field2(f[0]));
        if (f[3] == "i8 2") *iid = std::stoi(Field2(f[0]));
    }
    if (*vid < 0 || *iid < 0) {
        const int nxt = md.rbegin()->first + 1;
        auto n = [](int v) { return "!" + std::to_string(v); };
        std::vector<std::string> add = { n(nxt) + " = !{i32 0}", n(nxt + 1) + " = !{i32 3, i32 1}" };
        int row = SigRows(md, ins), k = nxt + 2;
        std::vector<std::string> ins2 = ins;
        for (int kind = 1; kind <= 2; ++kind) {
            int* slot = kind == 1 ? vid : iid;
            if (*slot >= 0) continue;
            const int eid = (int)ins2.size();
            add.push_back(n(k) + " = !{i32 " + std::to_string(eid) + ", !\"" +
                          (kind == 1 ? "SV_VertexID" : "SV_InstanceID") + "\", i8 5, i8 " + std::to_string(kind) +
                          ", " + n(nxt) + ", i8 0, i32 1, i8 1, i32 " + std::to_string(row) + ", i8 0, " + n(nxt + 1) +
                          "}");
            ins2.push_back(n(k));
            ++k;
            ++row;
            *slot = eid;
        }
        std::vector<std::string> sig2 = { n(k) };
        sig2.insert(sig2.end(), sig.begin() + 1, sig.end());
        add.push_back(n(k) + " = !{" + JoinArgs(ins2) + "}");
        add.push_back(n(k + 1) + " = !{" + JoinArgs(sig2) + "}");
        std::vector<std::string> entry2(entry.begin(), entry.begin() + 2);
        entry2.push_back(n(k + 1));
        entry2.insert(entry2.end(), entry.begin() + 3, entry.end());
        text = RStripNl(SetNode(text, ep, JoinArgs(entry2))) + "\n" + Join(add) + "\n";
    }
    std::vector<std::string> kept;
    for (const auto& l : llm::SplitLines(text))
        if (!StartsWith(l, "!dx.viewIdState = ")) kept.push_back(l);
    text = Join(kept);
    return true;
}

bool PsPrepare(std::string& text, int vsRows, int* pos, int* prim, int* inst, int* instRow, bool* perSample,
               std::string* why) {
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") { *why = "a pixel shader with no signature"; return false; }
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    std::vector<std::string> ins;
    if (sig[0] != "null") ins = llm::SplitArgs(md[std::stoi(sig[0].substr(1))]);
    *pos = *prim = *inst = -1;
    *perSample = text.find("dx.op.sampleIndex") != std::string::npos ||
                 text.find("dx.op.evalSampleIndex") != std::string::npos;
    const std::string instName = std::string("!\"") + kInstanceSemantic + "\"";
    for (const auto& e : ins) {
        const auto f = llm::SplitArgs(md[std::stoi(e.substr(1))]);
        if (f[1] == "!\"SV_Position\"") *pos = std::stoi(Field2(f[0]));
        if (f[1] == "!\"SV_PrimitiveID\"") *prim = std::stoi(Field2(f[0]));
        if (f[1] == instName) { *inst = std::stoi(Field2(f[0])); *instRow = std::stoi(Field2(f[8])); }
        const std::string interp = Field2(f[5]);
        if (interp == "6" || interp == "7") *perSample = true;
    }
    if (*pos < 0) { *why = "a pixel shader that does not read SV_Position"; return false; }
    if (*inst < 0) {
        const int row = (std::max)(SigRows(md, ins), vsRows);
        if (row > 31) { *why = "a pixel shader whose stages pass 32 rows already"; return false; }
        *instRow = row;
        const int nxt = md.rbegin()->first + 1;
        auto n = [](int v) { return "!" + std::to_string(v); };
        std::vector<std::string> add = { n(nxt) + " = !{i32 0}", n(nxt + 1) + " = !{i32 3, i32 1}" };
        std::vector<std::string> in2 = ins;
        *inst = (int)ins.size();
        add.push_back(n(nxt + 2) + " = !{i32 " + std::to_string(*inst) + ", !\"" + kInstanceSemantic +
                      "\", i8 5, i8 0, " + n(nxt) + ", i8 1, i32 1, i8 1, i32 " + std::to_string(row) + ", i8 0, " +
                      n(nxt + 1) + "}");
        in2.push_back(n(nxt + 2));
        if (*prim < 0) {
            *prim = (int)ins.size() + 1;
            add.push_back(n(nxt + 3) + " = !{i32 " + std::to_string(*prim) + ", !\"SV_PrimitiveID\", i8 5, i8 10, " +
                          n(nxt) + ", i8 1, i32 1, i8 1, i32 " + std::to_string(row) + ", i8 1, " + n(nxt + 1) + "}");
            in2.push_back(n(nxt + 3));
        }
        std::vector<std::string> sig2 = { n(nxt + 4) };
        sig2.insert(sig2.end(), sig.begin() + 1, sig.end());
        add.push_back(n(nxt + 4) + " = !{" + JoinArgs(in2) + "}");
        add.push_back(n(nxt + 5) + " = !{" + JoinArgs(sig2) + "}");
        std::vector<std::string> entry2(entry.begin(), entry.begin() + 2);
        entry2.push_back(n(nxt + 5));
        entry2.insert(entry2.end(), entry.begin() + 3, entry.end());
        text = RStripNl(SetNode(text, ep, JoinArgs(entry2))) + "\n" + Join(add) + "\n";
    } else if (*prim < 0) {
        *why = "a pixel shader with the shim's instance input and no SV_PrimitiveID";
        return false;
    }
    return true;
}

// A pixel shader part's entry: without its outputs (A), or as a compute
// shader (Q): no signature, numthreads(64, 1, 1), the shader model cs.
std::string PsEntry(const std::string& text, bool outputs, bool cs) {
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    const int nxt = md.rbegin()->first + 1;
    auto n = [](int v) { return "!" + std::to_string(v); };
    auto join = [](const std::vector<std::string>& v) {
        std::string o;
        for (size_t i = 0; i < v.size(); ++i) { if (i) o += ", "; o += v[i]; }
        return o;
    };
    if (cs) {
        std::string flags = "0";
        if (entry[4] != "null") {
            static const std::regex kF(R"(i32 0, i64 (-?\d+))");
            std::smatch fm;
            const std::string pn = md[std::stoi(entry[4].substr(1))];
            if (std::regex_search(pn, fm, kF)) flags = fm[1].str();
        }
        // The properties in place too, so the one node carrying the flags is
        // the one the validator's correction finds.
        const int props = entry[4] != "null" ? std::stoi(entry[4].substr(1)) : nxt + 1;
        std::vector<std::string> add = { n(nxt) + " = !{i32 64, i32 1, i32 1}" };
        const std::string pbody = "i32 0, i64 " + flags + ", i32 4, " + n(nxt);
        std::string t = text;
        if (entry[4] != "null") t = SetNode(t, props, pbody);
        else add.push_back(n(props) + " = !{" + pbody + "}");
        static const std::regex kSm(R"RX(^(!\d+ = !\{!)"(?:ps|vs)"(, i32 \d+, i32 \d+\}))RX");
        std::vector<std::string> e2(entry.begin(), entry.begin() + 2);
        e2.push_back("null");
        e2.push_back(entry[3]);
        e2.push_back(n(props));
        std::vector<std::string> out;
        for (auto l : llm::SplitLines(SetNode(t, ep, join(e2)))) {
            if (StartsWith(l, "!dx.viewIdState = ")) continue;
            out.push_back(std::regex_replace(l, kSm, "$1\"cs\"$2"));
        }
        return RStripNl(Join(out)) + "\n" + Join(add) + "\n";
    }
    if (outputs) return text;
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    std::vector<std::string> s2 = { sig[0], "null" };
    s2.insert(s2.end(), sig.begin() + 2, sig.end());
    std::vector<std::string> e2(entry.begin(), entry.begin() + 2);
    e2.push_back(n(nxt));
    e2.insert(e2.end(), entry.begin() + 3, entry.end());
    const std::vector<std::string> add = { n(nxt) + " = !{" + join(s2) + "}" };
    return RStripNl(SetNode(text, ep, join(e2))) + "\n" + Join(add) + "\n";
}

}  // namespace

int VsOutputRows(const std::string& text) {
    auto md = Md(text);
    const int ep = EntryId(text);
    if (ep < 0) return 0;
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") return 0;
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    if (sig[1] == "null") return 0;
    return SigRows(md, llm::SplitArgs(md[std::stoi(sig[1].substr(1))]));
}

int InRows(const std::string& text) {
    auto md = Md(text);
    const int ep = EntryId(text);
    if (ep < 0) return 0;
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") return 0;
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    if (sig[0] == "null") return 0;
    return SigRows(md, llm::SplitArgs(md[std::stoi(sig[0].substr(1))]));
}

// A hull shader's output primitive (0.99.0), field 5 of its state (tag 3 of
// its properties): 1 point, 2 line, 3 and 4 triangle (clockwise, counter); 0
// if it has none.
namespace {
// A field of a hull shader's state (tag 3): {patch constant function, input
// and output control points, domain, partitioning, output primitive, ...}.
int HsState(const std::string& text, size_t field) {
    auto md = Md(text);
    const int ep = EntryId(text);
    if (ep < 0) return 0;
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry.size() < 5 || entry[4] == "null") return 0;
    const auto props = llm::SplitArgs(md[std::stoi(entry[4].substr(1))]);
    for (size_t k = 0; k + 1 < props.size(); k += 2)
        if (props[k] == "i32 3") {
            const auto st = llm::SplitArgs(md[std::stoi(props[k + 1].substr(1))]);
            if (st.size() > field) return std::stoi(Field2(st[field]));
        }
    return 0;
}
}  // namespace

int HsOutputPrimitive(const std::string& text) { return HsState(text, 5); }
int HsDomain(const std::string& text) { return HsState(text, 3); }

const char* const kKeySemantic = "DXR_TIER11_KEY";
const char* const kTessSemantic = "DXR_TIER11_TESS";   // a domain shader's (0.99.0): instance, u, v
const char* const kKeyASemantic = "DXR_TIER11_KEYA";   // behind tessellation (0.99.0): domain points
const char* const kKeyBSemantic = "DXR_TIER11_KEYB";
const char* const kLi = "; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)";
const char* const kSo = "; StoreOutput(outputSigId,rowIndex,colIndex,value)";

namespace {

// split.py's _tess_words: a geometry shader's three domain points (0.99.0),
// from its vertices' DXR_TIER11_TESS (element `tid`), zeros past a line's two.
std::vector<std::string> TessWords(int tid, int nv) {
    std::vector<std::string> o;
    for (int v = 0; v < 3; ++v)
        for (int c = 1; c <= 2; ++c) {
            const std::string x = std::string("  %sp.") + (c == 1 ? "gu" : "gv") + std::to_string(v);
            if (v < nv)
                o.push_back(x + " = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(tid) + ", i32 0, i8 " +
                            std::to_string(c) + ", i32 " + std::to_string(v) + ")  " + kLi);
            else
                o.push_back(x + " = add i32 0, 0");
        }
    return o;
}

// split.py's _key_stores: KEY at element `kid`, behind tessellation KEYA and
// KEYB after it.
std::vector<std::string> KeyStores(int kid, const std::vector<std::string>& key, bool tess) {
    std::vector<std::vector<std::string>> rows = { key };
    if (tess) {
        rows.push_back({ "%sp.gu0", "%sp.gv0", "%sp.gu1" });
        rows.push_back({ "%sp.gv1", "%sp.gu2", "%sp.gv2" });
    }
    std::vector<std::string> o;
    for (size_t e = 0; e < rows.size(); ++e)
        for (size_t c = 0; c < rows[e].size(); ++c)
            o.push_back("  call void @dx.op.storeOutput.i32(i32 5, i32 " + std::to_string(kid + (int)e) +
                        ", i32 0, i8 " + std::to_string(c) + ", i32 " + rows[e][c] + ")  " + kSo);
    return o;
}

// split.py's _declare: the declarations a rewrite uses and the module lacks.
void Declare(std::vector<std::string>& lines, const std::vector<std::pair<std::string, std::string>>& decls) {
    std::vector<std::string> adds;
    for (const auto& kd : decls) {
        bool used = false, declared = false;
        for (const auto& l : lines) {
            if (l.find(kd.first) == std::string::npos) continue;
            if (StartsWith(l, "declare ")) declared = true;
            else used = true;
        }
        if (used && !declared) {
            adds.push_back("");
            adds.push_back("; Function Attrs: " + AttrText(kd.second.substr(kd.second.rfind(' ') + 1)));
            adds.push_back(kd.second);
        }
    }
    size_t last = 0;
    for (size_t k = 0; k < lines.size(); ++k)
        if (StartsWith(lines[k], "declare ") || lines[k] == "}") last = k;
    lines.insert(lines.begin() + last + 1, adds.begin(), adds.end());
}

bool HasShaderModel(const std::string& text, const char* kind) {
    const std::regex re(std::string(R"RX(^!\d+ = !\{!")RX") + kind + R"RX(", i32 \d+, i32 \d+\})RX");
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, re)) return true;
    return false;
}

// split.py's _entry_name and _insert_at_entry.
bool InsertAtEntry(std::vector<std::string>& lines, const std::string& entry0, const std::vector<std::string>& add) {
    static const std::regex kName(R"RX(@("[^"]+"|[\w.$-]+))RX");
    std::smatch m;
    if (!std::regex_search(entry0, m, kName)) return false;
    const std::string pre = "define void " + m[0].str() + "(";
    size_t fi = 0;
    while (fi < lines.size() && !StartsWith(lines[fi], pre)) ++fi;
    if (fi == lines.size()) return false;
    size_t at = fi + 1;
    if (at < lines.size() && !lines[at].empty() && lines[at].back() == ':') ++at;
    lines.insert(lines.begin() + at, add.begin(), add.end());
    return true;
}

std::vector<std::string> SigList(std::map<int, std::string>& md, const std::string& ref) {
    if (ref == "null") return {};
    return llm::SplitArgs(md[std::stoi(ref.substr(1))]);
}

}  // namespace

// split.py's gs_key (0.98.0): the geometry shader before a split pixel
// shader, writing DXR_TIER11_KEY (instance, input primitive, GS instance <<
// 16 | emits so far) at `rowOut` before every emit, the instance read from
// the vertex shader's DXR_TIER11_INSTANCE at `rowIn`. Behind tessellation
// (0.99.0) the instance comes in the domain shader's DXR_TIER11_TESS, and the
// key goes on with the triangle's domain points in KEYA and KEYB.
bool GsKey(const std::string& text0, int rowIn, int rowOut, std::string* out, std::string* why, bool tess) {
    static const std::regex kGs(R"RX(^!\d+ = !\{!"gs", i32 \d+, i32 \d+\})RX");
    bool gs = false;
    for (const auto& l : llm::SplitLines(text0))
        if (std::regex_search(l, kGs)) gs = true;
    if (!gs) { *why = "a geometry shader expected"; return false; }
    auto md = Md(text0);
    const int ep = EntryId(text0);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") { *why = "a geometry shader with no signature"; return false; }
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    std::vector<std::string> ins, outs;
    if (sig[0] != "null") ins = llm::SplitArgs(md[std::stoi(sig[0].substr(1))]);
    if (sig[1] != "null") outs = llm::SplitArgs(md[std::stoi(sig[1].substr(1))]);
    int instances = 1, nv = 0;
    if (entry[4] != "null") {
        const auto props = llm::SplitArgs(md[std::stoi(entry[4].substr(1))]);
        for (size_t k = 0; k + 1 < props.size(); k += 2)
            if (props[k] == "i32 1") {
                const auto st = llm::SplitArgs(md[std::stoi(props[k + 1].substr(1))]);
                if (st[2] != "i32 1") { *why = "a geometry shader writing a stream other than the first"; return false; }
                instances = std::stoi(Field2(st[4]));
                nv = st[0] == "i32 1" ? 1 : st[0] == "i32 2" ? 2 : st[0] == "i32 3" ? 3 : 0;
            }
    }
    if (tess && !nv) {
        *why = "a geometry shader behind tessellation whose input is not a point, a line or a triangle";
        return false;
    }
    int prim = -1;
    for (const auto& e : ins) {
        const auto f = llm::SplitArgs(md[std::stoi(e.substr(1))]);
        if (f[3] == "i8 10") prim = std::stoi(Field2(f[0]));
    }
    const int nxt = md.rbegin()->first + 1;
    auto n = [](int v) { return "!" + std::to_string(v); };
    std::vector<std::string> add = { n(nxt) + " = !{i32 0}", n(nxt + 1) + " = !{i32 3, i32 1}",
                                     n(nxt + 2) + " = !{i32 3, i32 7}" };
    const int iid = (int)ins.size();
    if (tess)
        add.push_back(n(nxt + 3) + " = !{i32 " + std::to_string(iid) + ", !\"" + kTessSemantic + "\", i8 5, i8 0, " +
                      n(nxt) + ", i8 1, i32 1, i8 3, i32 " + std::to_string(rowIn) + ", i8 0, " + n(nxt + 2) + "}");
    else
        add.push_back(n(nxt + 3) + " = !{i32 " + std::to_string(iid) + ", !\"" + kInstanceSemantic +
                      "\", i8 5, i8 0, " + n(nxt) + ", i8 1, i32 1, i8 1, i32 " + std::to_string(rowIn) + ", i8 0, " +
                      n(nxt + 1) + "}");
    std::vector<std::string> ins2 = ins;
    ins2.push_back(n(nxt + 3));
    if (prim < 0) {
        add.push_back(n(nxt + 4) + " = !{i32 " + std::to_string(iid + 1) + ", !\"SV_PrimitiveID\", i8 5, i8 10, " +
                      n(nxt) + ", i8 0, i32 1, i8 1, i32 -1, i8 -1, null}");
        ins2.push_back(n(nxt + 4));
    }
    const int kid = (int)outs.size();
    std::vector<std::string> names = { kKeySemantic };
    if (tess) { names.push_back(kKeyASemantic); names.push_back(kKeyBSemantic); }
    std::vector<std::string> outs2 = outs;
    for (size_t k = 0; k < names.size(); ++k) {
        add.push_back(n(nxt + 5 + (int)k) + " = !{i32 " + std::to_string(kid + (int)k) + ", !\"" + names[k] +
                      "\", i8 5, i8 0, " + n(nxt) + ", i8 1, i32 1, i8 3, i32 " + std::to_string(rowOut + (int)k) +
                      ", i8 0, " + n(nxt + 2) + "}");
        outs2.push_back(n(nxt + 5 + (int)k));
    }
    const int m = nxt + 5 + (int)names.size();
    std::vector<std::string> sig2 = { n(m), n(m + 1) };
    sig2.insert(sig2.end(), sig.begin() + 2, sig.end());
    add.push_back(n(m) + " = !{" + JoinArgs(ins2) + "}");
    add.push_back(n(m + 1) + " = !{" + JoinArgs(outs2) + "}");
    add.push_back(n(m + 2) + " = !{" + JoinArgs(sig2) + "}");
    std::vector<std::string> entry2(entry.begin(), entry.begin() + 2);
    entry2.push_back(n(m + 2));
    entry2.insert(entry2.end(), entry.begin() + 3, entry.end());
    std::vector<std::string> lines;
    for (const auto& l : llm::SplitLines(SetNode(text0, ep, JoinArgs(entry2))))
        if (!StartsWith(l, "!dx.viewIdState = ")) lines.push_back(l);
    size_t fi = 0;
    while (fi < lines.size() && !StartsWith(lines[fi], "define void @")) ++fi;
    if (fi == lines.size()) { *why = "a geometry shader with no function"; return false; }
    size_t at = fi + 1;
    if (at < lines.size() && !lines[at].empty() && lines[at].back() == ':') ++at;
    std::vector<std::string> init = {
        "  %sp.gc = alloca i32, align 4",
        "  store i32 0, i32* %sp.gc, align 4",
        "  %sp.gi = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(iid) +
            ", i32 0, i8 0, i32 0)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)",
        "  %sp.gp = call i32 @dx.op.primitiveID.i32(i32 108)  ; PrimitiveID()",
        instances > 1 ? "  %sp.gg = call i32 @dx.op.gsInstanceID.i32(i32 100)  ; GSInstanceID()"
                      : "  %sp.gg = add i32 0, 0",
        "  %sp.gh = shl i32 %sp.gg, 16" };
    if (tess) for (const auto& l : TessWords(iid, nv)) init.push_back(l);
    lines.insert(lines.begin() + at, init.begin(), init.end());
    static const std::regex kEmit(R"RX(@dx\.op\.(emitStream|emitThenCutStream)\(i32 (97|99), )RX");
    std::vector<std::string> o2;
    int ne = 0;
    for (const auto& l : lines) {
        if (std::regex_search(l, kEmit)) {
            const std::string k = std::to_string(ne);
            o2.push_back("  %sp.gc" + k + " = load i32, i32* %sp.gc, align 4");
            o2.push_back("  %sp.gs" + k + " = or i32 %sp.gh, %sp.gc" + k);
            for (const auto& st : KeyStores(kid, { "%sp.gi", "%sp.gp", "%sp.gs" + k }, tess)) o2.push_back(st);
            o2.push_back(l);
            o2.push_back("  %sp.gd" + k + " = add i32 %sp.gc" + k + ", 1");
            o2.push_back("  store i32 %sp.gd" + k + ", i32* %sp.gc, align 4");
            ++ne;
            continue;
        }
        o2.push_back(l);
    }
    lines = o2;
    std::vector<std::string> adds;
    const std::pair<const char*, const char*> decls[] = {
        { "@dx.op.loadInput.i32(", "declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE" },
        { "@dx.op.storeOutput.i32(", "declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #RQNW" },
        { "@dx.op.primitiveID.i32(", "declare i32 @dx.op.primitiveID.i32(i32) #RQNONE" },
        { "@dx.op.gsInstanceID.i32(", "declare i32 @dx.op.gsInstanceID.i32(i32) #RQNONE" } };
    for (const auto& kd : decls) {
        bool used = false, declared = false;
        for (const auto& l : lines) {
            if (l.find(kd.first) == std::string::npos) continue;
            if (StartsWith(l, "declare ")) declared = true;
            else used = true;
        }
        if (used && !declared) {
            const std::string d = kd.second;
            adds.push_back("");
            adds.push_back("; Function Attrs: " + AttrText(d.substr(d.rfind(' ') + 1)));
            adds.push_back(d);
        }
    }
    size_t last = 0;
    for (size_t k = 0; k < lines.size(); ++k)
        if (StartsWith(lines[k], "declare ") || lines[k] == "}") last = k;
    lines.insert(lines.begin() + last + 1, adds.begin(), adds.end());
    std::string err;
    *out = ResolveAttrs(RStripNl(Join(lines)) + "\n" + Join(add) + "\n", &err);
    if (!err.empty()) { *why = err; return false; }
    return true;
}

// split.py's mesh_rows (0.108.0): a mesh shader's vertex output rows and
// primitive output rows, which a pixel shader behind it sees one after the
// other.
int MeshRows(const std::string& text) {
    auto md = Md(text);
    const int ep = EntryId(text);
    if (ep < 0) return 0;
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") return 0;
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    const int v = sig[1] != "null" ? SigRows(md, llm::SplitArgs(md[std::stoi(sig[1].substr(1))])) : 0;
    const int p = sig.size() > 2 && sig[2] != "null" ? SigRows(md, llm::SplitArgs(md[std::stoi(sig[2].substr(1))])) : 0;
    return v + p;
}

// split.py's ms_key (0.108.0): the mesh shader before a split pixel shader,
// writing a per-primitive DXR_TIER11_KEY (its group x, y | z << 16, the
// primitive's index) beside every EmitIndices; `row` the key's row at the
// pixel shader.
bool MsKey(const std::string& text0, int row, std::string* out, std::string* why) {
    if (!HasShaderModel(text0, "ms")) { *why = "a mesh shader expected"; return false; }
    auto md = Md(text0);
    const int ep = EntryId(text0);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") { *why = "a mesh shader with no signature"; return false; }
    auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    while (sig.size() < 3) sig.push_back("null");
    const int verts = sig[1] != "null" ? SigRows(md, llm::SplitArgs(md[std::stoi(sig[1].substr(1))])) : 0;
    std::vector<std::string> prims;
    if (sig[2] != "null") prims = llm::SplitArgs(md[std::stoi(sig[2].substr(1))]);
    const int prow = row - verts;
    if (prow < SigRows(md, prims) || row > 31) {
        *why = "a mesh shader whose outputs leave no row for the key";
        return false;
    }
    static const std::regex kEmit(R"RX(@dx\.op\.emitIndices\(i32 169, ([^,]+),)RX");
    {
        bool any = false;
        for (const auto& l : llm::SplitLines(text0))
            if (std::regex_search(l, kEmit)) any = true;
        if (!any) {
            *why = "a mesh shader that emits no indices (it draws nothing, and the key would be written nowhere)";
            return false;
        }
    }
    const int nxt = md.rbegin()->first + 1;
    auto n = [](int v) { return "!" + std::to_string(v); };
    const int kid = (int)prims.size();
    std::vector<std::string> prims2 = prims;
    prims2.push_back(n(nxt + 2));
    std::vector<std::string> sig2(sig.begin(), sig.begin() + 2);
    sig2.push_back(n(nxt + 3));
    sig2.insert(sig2.end(), sig.begin() + 3, sig.end());
    std::vector<std::string> add = {
        n(nxt) + " = !{i32 0}", n(nxt + 1) + " = !{i32 3, i32 7}",
        n(nxt + 2) + " = !{i32 " + std::to_string(kid) + ", !\"" + kKeySemantic + "\", i8 5, i8 0, " + n(nxt) +
            ", i8 1, i32 1, i8 3, i32 " + std::to_string(prow) + ", i8 0, " + n(nxt + 1) + "}",
        n(nxt + 3) + " = !{" + JoinArgs(prims2) + "}",
        n(nxt + 4) + " = !{" + JoinArgs(sig2) + "}" };
    std::vector<std::string> entry2(entry.begin(), entry.begin() + 2);
    entry2.push_back(n(nxt + 4));
    entry2.insert(entry2.end(), entry.begin() + 3, entry.end());
    std::vector<std::string> lines;
    for (const auto& l : llm::SplitLines(SetNode(text0, ep, JoinArgs(entry2))))
        if (!StartsWith(l, "!dx.viewIdState = ")) lines.push_back(l);
    size_t fi = 0;
    while (fi < lines.size() && !StartsWith(lines[fi], "define void @")) ++fi;
    if (fi == lines.size()) { *why = "a mesh shader with no function"; return false; }
    size_t at = fi + 1;
    if (at < lines.size() && !lines[at].empty() && lines[at].back() == ':') ++at;
    // Behind an amplification shader (0.117.0), the part B (or F) asfed.inc
    // makes: mesh groups under different amplification groups share their
    // group ids, so the group is its place in the whole draw, %sp.gl, which
    // its entry block defines from the key.
    size_t fedAt = lines.size();
    for (size_t k = 0; k < lines.size() && fedAt == lines.size(); ++k)
        if (StartsWith(lines[k], "  %sp.gl = add i32 %sp.l4, %sp.kb")) fedAt = k;
    const bool fed = fedAt < lines.size();
    // Behind an amplification shader with no query in the mesh shader
    // (0.122.0), MsAsKey's: its entry block defines the key's group words and
    // %sp.kh, the high bits of the mesh group's place, which go beside the
    // primitive.
    bool askey = false;
    for (const auto& l : lines)
        if (StartsWith(l, "  %sp.kh = shl i32 %sp.kh0, 8")) askey = true;
    if (fed) {
        const std::vector<std::string> init = { "  %sp.kgx = add i32 %sp.gl, 0", "  %sp.kgyz = add i32 0, 0" };
        lines.insert(lines.begin() + fedAt + 1, init.begin(), init.end());
    } else if (askey) {
    } else {
        const std::vector<std::string> init = {
            "  %sp.kgx = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)",
            "  %sp.kgy = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)",
            "  %sp.kgz = call i32 @dx.op.groupId.i32(i32 94, i32 2)  ; GroupId(component)",
            "  %sp.kgh = shl i32 %sp.kgz, 16",
            "  %sp.kgyz = or i32 %sp.kgy, %sp.kgh" };
        lines.insert(lines.begin() + at, init.begin(), init.end());
    }
    std::vector<std::string> o2;
    int nk = 0;
    for (const auto& l : lines) {
        o2.push_back(l);
        std::smatch m;
        if (StartsWith(l, "  ") && std::regex_search(l, m, kEmit)) {
            std::string p = m[1].str();
            while (!p.empty() && p.front() == ' ') p.erase(0, 1);
            while (!p.empty() && p.back() == ' ') p.pop_back();
            std::string pv = p.substr(p.find(' ') + 1);
            if (askey) {
                o2.push_back("  %sp.kp" + std::to_string(nk) + " = or i32 " + pv + ", %sp.kh");
                pv = "%sp.kp" + std::to_string(nk++);
            }
            const std::string vals[3] = { "%sp.kgx", "%sp.kgyz", pv };
            for (int c = 0; c < 3; ++c)
                o2.push_back("  call void @dx.op.storePrimitiveOutput.i32(i32 172, i32 " + std::to_string(kid) +
                             ", i32 0, i8 " + std::to_string(c) + ", i32 " + vals[c] + ", " + p +
                             ")  ; StorePrimitiveOutput(outputSigId,rowIndex,colIndex,value,primitiveIndex)");
        }
    }
    lines = o2;
    std::vector<std::string> adds;
    const std::pair<const char*, const char*> decls[] = {
        { "@dx.op.groupId.i32(", "declare i32 @dx.op.groupId.i32(i32, i32) #RQNONE" },
        { "@dx.op.storePrimitiveOutput.i32(",
          "declare void @dx.op.storePrimitiveOutput.i32(i32, i32, i32, i8, i32, i32) #RQNW" } };
    for (const auto& kd : decls) {
        if (fed && kd.first == decls[0].first) continue;
        bool declared = false;
        for (const auto& l : lines)
            if (StartsWith(l, "declare ") && l.find(kd.first) != std::string::npos) declared = true;
        if (!declared) {
            const std::string d = kd.second;
            adds.push_back("");
            adds.push_back("; Function Attrs: " + AttrText(d.substr(d.rfind(' ') + 1)));
            adds.push_back(d);
        }
    }
    size_t last = 0;
    for (size_t k = 0; k < lines.size(); ++k)
        if (StartsWith(lines[k], "declare ") || lines[k] == "}") last = k;
    lines.insert(lines.begin() + last + 1, adds.begin(), adds.end());
    std::string err;
    *out = ResolveAttrs(RStripNl(Join(lines)) + "\n" + Join(add) + "\n", &err);
    if (!err.empty()) { *why = err; return false; }
    return true;
}

// split.py's hs_inst (0.99.0): the hull shader before a split pixel shader,
// the draw's instance through it, from input control point 0 at `rowIn` to
// every output control point at `rowOut`.
bool HsInst(const std::string& text, int rowIn, int rowOut, std::string* out, std::string* why) {
    if (!HasShaderModel(text, "hs")) { *why = "a hull shader expected"; return false; }
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") { *why = "a hull shader with no signature"; return false; }
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    const auto ins = SigList(md, sig[0]), outs = SigList(md, sig[1]);
    const int nxt = md.rbegin()->first + 1;
    auto n = [](int v) { return "!" + std::to_string(v); };
    const int iid = (int)ins.size(), oid = (int)outs.size();
    auto ins2 = ins, outs2 = outs;
    ins2.push_back(n(nxt + 2));
    outs2.push_back(n(nxt + 3));
    std::vector<std::string> sig2 = { n(nxt + 4), n(nxt + 5) };
    sig2.insert(sig2.end(), sig.begin() + 2, sig.end());
    const std::vector<std::string> add = {
        n(nxt) + " = !{i32 0}", n(nxt + 1) + " = !{i32 3, i32 1}",
        n(nxt + 2) + " = !{i32 " + std::to_string(iid) + ", !\"" + kInstanceSemantic + "\", i8 5, i8 0, " + n(nxt) +
            ", i8 1, i32 1, i8 1, i32 " + std::to_string(rowIn) + ", i8 0, " + n(nxt + 1) + "}",
        n(nxt + 3) + " = !{i32 " + std::to_string(oid) + ", !\"" + kInstanceSemantic + "\", i8 5, i8 0, " + n(nxt) +
            ", i8 1, i32 1, i8 1, i32 " + std::to_string(rowOut) + ", i8 0, " + n(nxt + 1) + "}",
        n(nxt + 4) + " = !{" + JoinArgs(ins2) + "}", n(nxt + 5) + " = !{" + JoinArgs(outs2) + "}",
        n(nxt + 6) + " = !{" + JoinArgs(sig2) + "}" };
    std::vector<std::string> entry2(entry.begin(), entry.begin() + 2);
    entry2.push_back(n(nxt + 6));
    entry2.insert(entry2.end(), entry.begin() + 3, entry.end());
    std::vector<std::string> lines;
    for (const auto& l : llm::SplitLines(SetNode(text, ep, JoinArgs(entry2))))
        if (!StartsWith(l, "!dx.viewIdState = ")) lines.push_back(l);
    if (!InsertAtEntry(lines, entry[0], {
            "  %sp.hi = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(iid) + ", i32 0, i8 0, i32 0)  " +
                kLi,
            "  call void @dx.op.storeOutput.i32(i32 5, i32 " + std::to_string(oid) + ", i32 0, i8 0, i32 %sp.hi)  " +
                kSo })) {
        *why = "a hull shader whose entry function is not found";
        return false;
    }
    Declare(lines, { { "@dx.op.loadInput.i32(", "declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE" },
                     { "@dx.op.storeOutput.i32(", "declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #RQNW" } });
    std::string err;
    *out = ResolveAttrs(RStripNl(Join(lines)) + "\n" + Join(add) + "\n", &err);
    if (!err.empty()) { *why = err; return false; }
    return true;
}

// split.py's ds_tess (0.99.0): the domain shader before a split pixel shader,
// writing a uint3 DXR_TIER11_TESS at `rowOut`: the draw's instance (the hull
// shader's at `rowIn`) and its domain location's u and v as bits.
bool DsTess(const std::string& text, int rowIn, int rowOut, std::string* out, std::string* why) {
    if (!HasShaderModel(text, "ds")) { *why = "a domain shader expected"; return false; }
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") { *why = "a domain shader with no signature"; return false; }
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    const auto ins = SigList(md, sig[0]), outs = SigList(md, sig[1]);
    const int nxt = md.rbegin()->first + 1;
    auto n = [](int v) { return "!" + std::to_string(v); };
    const int iid = (int)ins.size(), oid = (int)outs.size();
    auto ins2 = ins, outs2 = outs;
    ins2.push_back(n(nxt + 3));
    outs2.push_back(n(nxt + 4));
    std::vector<std::string> sig2 = { n(nxt + 5), n(nxt + 6) };
    sig2.insert(sig2.end(), sig.begin() + 2, sig.end());
    const std::vector<std::string> add = {
        n(nxt) + " = !{i32 0}", n(nxt + 1) + " = !{i32 3, i32 1}", n(nxt + 2) + " = !{i32 3, i32 7}",
        n(nxt + 3) + " = !{i32 " + std::to_string(iid) + ", !\"" + kInstanceSemantic + "\", i8 5, i8 0, " + n(nxt) +
            ", i8 1, i32 1, i8 1, i32 " + std::to_string(rowIn) + ", i8 0, " + n(nxt + 1) + "}",
        n(nxt + 4) + " = !{i32 " + std::to_string(oid) + ", !\"" + kTessSemantic + "\", i8 5, i8 0, " + n(nxt) +
            ", i8 1, i32 1, i8 3, i32 " + std::to_string(rowOut) + ", i8 0, " + n(nxt + 2) + "}",
        n(nxt + 5) + " = !{" + JoinArgs(ins2) + "}", n(nxt + 6) + " = !{" + JoinArgs(outs2) + "}",
        n(nxt + 7) + " = !{" + JoinArgs(sig2) + "}" };
    std::vector<std::string> entry2(entry.begin(), entry.begin() + 2);
    entry2.push_back(n(nxt + 7));
    entry2.insert(entry2.end(), entry.begin() + 3, entry.end());
    std::vector<std::string> lines;
    for (const auto& l : llm::SplitLines(SetNode(text, ep, JoinArgs(entry2))))
        if (!StartsWith(l, "!dx.viewIdState = ")) lines.push_back(l);
    const std::string o = std::to_string(oid);
    if (!InsertAtEntry(lines, entry[0], {
            "  %sp.ti = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(iid) + ", i32 0, i8 0, i32 0)  " +
                kLi,
            "  %sp.tu0 = call float @dx.op.domainLocation.f32(i32 105, i8 0)  ; DomainLocation(component)",
            "  %sp.tv0 = call float @dx.op.domainLocation.f32(i32 105, i8 1)  ; DomainLocation(component)",
            "  %sp.tu = bitcast float %sp.tu0 to i32", "  %sp.tv = bitcast float %sp.tv0 to i32",
            "  call void @dx.op.storeOutput.i32(i32 5, i32 " + o + ", i32 0, i8 0, i32 %sp.ti)  " + kSo,
            "  call void @dx.op.storeOutput.i32(i32 5, i32 " + o + ", i32 0, i8 1, i32 %sp.tu)  " + kSo,
            "  call void @dx.op.storeOutput.i32(i32 5, i32 " + o + ", i32 0, i8 2, i32 %sp.tv)  " + kSo })) {
        *why = "a domain shader whose entry function is not found";
        return false;
    }
    Declare(lines, { { "@dx.op.loadInput.i32(", "declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE" },
                     { "@dx.op.storeOutput.i32(", "declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #RQNW" },
                     { "@dx.op.domainLocation.f32(", "declare float @dx.op.domainLocation.f32(i32, i8) #RQNONE" } });
    std::string err;
    *out = ResolveAttrs(RStripNl(Join(lines)) + "\n" + Join(add) + "\n", &err);
    if (!err.empty()) { *why = err; return false; }
    return true;
}

// split.py's tess_gs (0.99.0): the pass-through geometry shader the shim adds
// behind tessellation when there is none, one invocation a tessellated
// triangle (or line, `nv` 2, or point, 1), its vertices emitted as one strip
// in the pipeline's own order (input vertex (i + nv - rot) % nv emitted i-th,
// 0.102.0), writing what the pixel shader `ps` reads from the domain shader
// `ds`'s outputs of the same semantic, and the key; with `allOutputs` (0.102.0)
// every other output of the domain shader too, in rows after the key's.
bool TessGs(const std::string& ds, const std::string& ps, int rowTess, int rowKey, int nv, std::string* out,
            std::string* why, int rot, bool allOutputs) {
    (void)rowTess;   // the domain shader's DXR_TIER11_TESS is found by name
    auto dmd = Md(ds), pmd = Md(ps);
    const auto dentry = llm::SplitArgs(dmd[EntryId(ds)]);
    const auto pentry = llm::SplitArgs(pmd[EntryId(ps)]);
    if (dentry[2] == "null" || pentry[2] == "null") { *why = "a stage behind tessellation with no signature"; return false; }
    const auto dsig = llm::SplitArgs(dmd[std::stoi(dentry[2].substr(1))]);
    const auto douts = SigList(dmd, dsig[1]);
    const auto psig = llm::SplitArgs(pmd[std::stoi(pentry[2].substr(1))]);
    const auto pins = SigList(pmd, psig[0]);
    std::vector<std::string> nodes;
    std::map<std::pair<char, int>, int> memo;
    auto newNode = [&](const std::string& body) {
        nodes.push_back("!" + std::to_string(nodes.size()) + " = !{" + body + "}");
        return (int)nodes.size() - 1;
    };
    std::function<int(std::map<int, std::string>&, int, char)> copy = [&](std::map<int, std::string>& md, int nid,
                                                                          char src) -> int {
        auto it = memo.find({ src, nid });
        if (it != memo.end()) return it->second;
        static const std::regex kRef(R"(!(\d+))");
        const std::string b = md[nid];
        std::string body;
        size_t pos = 0;
        for (std::sregex_iterator r(b.begin(), b.end(), kRef), e; r != e; ++r) {
            body += b.substr(pos, r->position() - pos);
            body += "!" + std::to_string(copy(md, std::stoi((*r)[1].str()), src));
            pos = r->position() + r->length();
        }
        body += b.substr(pos);
        const int id = newNode(body);
        memo[{ src, nid }] = id;
        return id;
    };
    static const std::regex kVer(R"(^!dx\.version = !\{!(\d+)\})"), kVal(R"(^!dx\.valver = !\{!(\d+)\})");
    static const std::regex kSm(R"RX(^!\d+ = !\{!"ds", i32 (\d+), i32 (\d+)\})RX");
    int ver = -1, val = -1;
    std::string smMaj, smMin;
    std::vector<std::string> head;
    for (const auto& l : llm::SplitLines(ds)) {
        std::smatch m;
        if (std::regex_search(l, m, kVer)) ver = std::stoi(m[1].str());
        if (std::regex_search(l, m, kVal)) val = std::stoi(m[1].str());
        if (smMaj.empty() && std::regex_search(l, m, kSm)) { smMaj = m[1].str(); smMin = m[2].str(); }
        if (StartsWith(l, "target ")) head.push_back(l);
    }
    if (ver < 0 || val < 0 || smMaj.empty()) { *why = "a domain shader expected"; return false; }
    const int nVer = copy(dmd, ver, 'd');
    const int nVal = copy(dmd, val, 'd');
    const int nSm = newNode("!\"gs\", i32 " + smMaj + ", i32 " + smMin);
    const int zero = newNode("i32 0");
    std::vector<int> ins;
    int tid = -1;
    for (const auto& d : douts) {
        const auto f = llm::SplitArgs(dmd[std::stoi(d.substr(1))]);
        if (f[1] == std::string("!\"") + kTessSemantic + "\"") tid = std::stoi(Field2(f[0]));
        ins.push_back(copy(dmd, std::stoi(d.substr(1)), 'd'));
    }
    if (tid < 0) { *why = "a domain shader without the shim's DXR_TIER11_TESS"; return false; }
    const int pidIn = (int)ins.size();
    ins.push_back(newNode("i32 " + std::to_string(pidIn) + ", !\"SV_PrimitiveID\", i8 5, i8 10, !" +
                          std::to_string(zero) + ", i8 0, i32 1, i8 1, i32 -1, i8 -1, null"));
    static const std::map<std::string, std::pair<std::string, std::string>> kOv = {
        { "9", { "f32", "float" } }, { "4", { "i32", "i32" } }, { "5", { "i32", "i32" } },
        { "8", { "f16", "half" } }, { "2", { "i16", "i16" } }, { "3", { "i16", "i16" } } };
    struct Copy { int oid, did, rows, cols; std::pair<std::string, std::string> ov; };
    std::vector<int> outs;
    std::vector<Copy> copies;
    int pidOut = -1;
    for (const auto& e : pins) {
        const auto f = llm::SplitArgs(pmd[std::stoi(e.substr(1))]);
        const int kind = std::stoi(Field2(f[3]));
        if (kind >= 12 && kind <= 15) continue;   // made by the rasterizer
        if (!(kind == 0 || (kind >= 3 && kind <= 7) || kind == 10)) {
            *why = "a pixel shader behind tessellation reading " + f[1] + ", which a geometry shader cannot write";
            return false;
        }
        const int oid = (int)outs.size();
        const int rows = std::stoi(Field2(f[6])), cols = std::stoi(Field2(f[7]));
        const int mask = newNode("i32 3, i32 " + std::to_string((1 << cols) - 1));
        const int sem = copy(pmd, std::stoi(f[4].substr(1)), 'p');
        std::vector<std::string> el = { "i32 " + std::to_string(oid), f[1], f[2], f[3], "!" + std::to_string(sem) };
        el.insert(el.end(), f.begin() + 5, f.begin() + 10);
        el.push_back("!" + std::to_string(mask));
        outs.push_back(newNode(JoinArgs(el)));
        if (kind == 10) { pidOut = oid; continue; }
        const std::vector<std::string>* src = nullptr;
        std::vector<std::string> g, found;
        for (const auto& d : douts) {
            g = llm::SplitArgs(dmd[std::stoi(d.substr(1))]);
            if (g[1] == f[1] && dmd[std::stoi(g[4].substr(1))] == pmd[std::stoi(f[4].substr(1))]) found = g;
        }
        if (!found.empty()) src = &found;
        if (!src) {
            *why = "a pixel shader behind tessellation reading " + f[1] + ", which its domain shader does not write";
            return false;
        }
        const auto ov = kOv.find(Field2(f[2]));
        if (std::stoi(Field2(found[6])) < rows || std::stoi(Field2(found[7])) < cols || ov == kOv.end()) {
            *why = "a pixel shader behind tessellation reading " + f[1] + " as its domain shader does not write it";
            return false;
        }
        copies.push_back({ oid, std::stoi(Field2(found[0])), rows, cols, ov->second });
    }
    const int kid = (int)outs.size();
    const int km = newNode("i32 3, i32 7");
    const char* const keyNames[3] = { kKeySemantic, kKeyASemantic, kKeyBSemantic };
    for (int k = 0; k < 3; ++k)
        outs.push_back(newNode("i32 " + std::to_string(kid + k) + ", !\"" + keyNames[k] + "\", i8 5, i8 0, !" +
                               std::to_string(zero) + ", i8 1, i32 1, i8 3, i32 " + std::to_string(rowKey + k) +
                               ", i8 0, !" + std::to_string(km)));
    if (allOutputs) {
        // Stream output declared (0.102.0): it may name any of them.
        std::set<int> taken;
        for (const auto& c : copies) taken.insert(c.did);
        int row = rowKey + 3;
        for (const auto& d : douts) {
            const auto g = llm::SplitArgs(dmd[std::stoi(d.substr(1))]);
            const int did = std::stoi(Field2(g[0]));
            if (taken.count(did) || g[1] == std::string("!\"") + kTessSemantic + "\"") continue;
            const int kind = std::stoi(Field2(g[3]));
            const auto ov = kOv.find(Field2(g[2]));
            if (!(kind == 0 || (kind >= 3 && kind <= 7)) || ov == kOv.end()) {
                *why = "a domain shader output " + g[1] + " a geometry shader cannot pass on";
                return false;
            }
            const int oid = (int)outs.size();
            const int rows = std::stoi(Field2(g[6])), cols = std::stoi(Field2(g[7]));
            const int mask = newNode("i32 3, i32 " + std::to_string((1 << cols) - 1));
            const int sem = copy(dmd, std::stoi(g[4].substr(1)), 'd');
            std::vector<std::string> el = { "i32 " + std::to_string(oid), g[1], g[2], g[3], "!" + std::to_string(sem) };
            el.insert(el.end(), g.begin() + 5, g.begin() + 8);
            el.push_back("i32 " + std::to_string(row));
            el.push_back(g[9]);
            el.push_back("!" + std::to_string(mask));
            outs.push_back(newNode(JoinArgs(el)));
            copies.push_back({ oid, did, rows, cols, ov->second });
            row += rows;
        }
    }
    auto refs = [](const std::vector<int>& v) {
        std::vector<std::string> o;
        for (int x : v) o.push_back("!" + std::to_string(x));
        return JoinArgs(o);
    };
    const int nIn = newNode(refs(ins));
    const int nOut = newNode(refs(outs));
    const int nSig = newNode("!" + std::to_string(nIn) + ", !" + std::to_string(nOut) + ", null");
    if (nv < 1 || nv > 3) { *why = "a tessellated primitive that is not a point, a line or a triangle"; return false; }
    const int nSt = newNode("i32 " + std::to_string(nv) + ", i32 " + std::to_string(nv) + ", i32 1, i32 " +
                            std::to_string(nv == 1 ? 1 : nv == 2 ? 3 : 5) + ", i32 1");
    const int nProps = newNode("i32 0, i64 0, i32 1, !" + std::to_string(nSt));
    const int nEp = newNode("void ()* @main, !\"main\", !" + std::to_string(nSig) + ", null, !" +
                            std::to_string(nProps));
    std::vector<std::string> body = {
        "define void @main() {", "  %sp.gp = call i32 @dx.op.primitiveID.i32(i32 108)  ; PrimitiveID()",
        "  %sp.gi = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(tid) + ", i32 0, i8 0, i32 0)  " +
            kLi };
    for (const auto& l : TessWords(tid, nv)) body.push_back(l);
    std::set<std::pair<std::string, std::string>> used = { { "i32", "i32" } };
    for (int v = 0; v < nv; ++v) {
        for (const auto& c : copies) {
            used.insert(c.ov);
            for (int r = 0; r < c.rows; ++r)
                for (int col = 0; col < c.cols; ++col) {
                    const std::string x = "%sp.c" + std::to_string(v) + "." + std::to_string(c.oid) + "." +
                                          std::to_string(r) + "." + std::to_string(col);
                    body.push_back("  " + x + " = call " + c.ov.second + " @dx.op.loadInput." + c.ov.first +
                                   "(i32 4, i32 " + std::to_string(c.did) + ", i32 " + std::to_string(r) + ", i8 " +
                                   std::to_string(col) + ", i32 " + std::to_string((v + nv - rot) % nv) + ")  " + kLi);
                    body.push_back("  call void @dx.op.storeOutput." + c.ov.first + "(i32 5, i32 " +
                                   std::to_string(c.oid) + ", i32 " + std::to_string(r) + ", i8 " +
                                   std::to_string(col) + ", " + c.ov.second + " " + x + ")  " + kSo);
                }
        }
        if (pidOut >= 0)
            body.push_back("  call void @dx.op.storeOutput.i32(i32 5, i32 " + std::to_string(pidOut) +
                           ", i32 0, i8 0, i32 %sp.gp)  " + kSo);
        for (const auto& l : KeyStores(kid, { "%sp.gi", "%sp.gp", std::to_string(v) }, true)) body.push_back(l);
        body.push_back("  call void @dx.op.emitStream(i32 97, i8 0)  ; EmitStream(streamId)");
    }
    body.push_back("  ret void");
    body.push_back("}");
    std::vector<std::string> all = head;
    all.push_back("");
    all.insert(all.end(), body.begin(), body.end());
    for (const auto& u : used) {
        all.insert(all.end(), { "", "; Function Attrs: nounwind readnone",
                                "declare " + u.second + " @dx.op.loadInput." + u.first + "(i32, i32, i32, i8, i32) #0",
                                "", "; Function Attrs: nounwind",
                                "declare void @dx.op.storeOutput." + u.first + "(i32, i32, i32, i8, " + u.second +
                                    ") #1" });
    }
    all.insert(all.end(), { "", "; Function Attrs: nounwind readnone", "declare i32 @dx.op.primitiveID.i32(i32) #0",
                            "", "; Function Attrs: nounwind", "declare void @dx.op.emitStream(i32, i8) #1", "",
                            "attributes #0 = { nounwind readnone }", "attributes #1 = { nounwind }", "",
                            "!dx.version = !{!" + std::to_string(nVer) + "}",
                            "!dx.valver = !{!" + std::to_string(nVal) + "}",
                            "!dx.shaderModel = !{!" + std::to_string(nSm) + "}",
                            "!dx.entryPoints = !{!" + std::to_string(nEp) + "}", "" });
    all.insert(all.end(), nodes.begin(), nodes.end());
    *out = Join(all) + "\n";
    return true;
}

// split.py's scratch_reg (0.101.0): a part's node pool at u`reg`.
// split.py's quiet_stage (0.103.0): a geometry or hull shader for a split
// pixel shader's passes before its last, its UAV writes removed.
bool QuietStage(const std::string& text, std::string* out, std::string* why) {
    std::vector<std::string> lines;
    for (size_t at = 0;;) {
        const size_t nl = text.find('\n', at);
        lines.push_back(text.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    static const std::regex kOp(R"RX(@dx\.op\.[\w.]+\(i32 (\d+)[,)])RX");
    static const std::regex kDef(R"RX(^  (%[\w.]+) = )RX");
    static const int kWrites[] = { 67, 69, 70, 78, 79, 140, 225 };
    std::vector<std::string> kept;
    int removed = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        std::smatch m;
        bool write = false;
        if (StartsWith(l, "  ") && l.find(" call ") != std::string::npos && std::regex_search(l, m, kOp)) {
            const int op = std::stoi(m[1].str());
            for (int w : kWrites) write = write || op == w;
        }
        if (!write) {
            kept.push_back(l);
            continue;
        }
        std::smatch d;
        if (std::regex_search(l, d, kDef)) {
            std::string esc;
            for (char c : d[1].str()) {
                if (c == '.') esc += "\\.";
                else esc += c;
            }
            const std::regex use(esc + "(?![\\w.])");
            // Within its own function: a hull shader's two number apart.
            size_t lo = 0, hi = lines.size();
            for (size_t k = 0; k < i; ++k)
                if (StartsWith(lines[k], "define ")) lo = k;
            for (size_t k = i; k < lines.size(); ++k)
                if (lines[k] == "}") { hi = k; break; }
            for (size_t k = lo; k < hi; ++k)
                if (k != i && std::regex_search(lines[k], use)) {
                    *why = "a stage before a split pixel shader that uses the result of a UAV write (dx.op " +
                           m[1].str() + ")";
                    return false;
                }
        }
        ++removed;
    }
    if (!removed) {
        *out = text;
        return true;
    }
    std::string body;
    for (size_t i = 0; i < kept.size(); ++i) {
        if (i) body += '\n';
        body += kept[i];
    }
    static const std::regex kDecl(R"RX(^declare .*?(@dx\.op\.[\w.]+)\()RX");
    std::vector<std::string> fin;
    for (const auto& l : kept) {
        std::smatch d;
        if (std::regex_search(l, d, kDecl)) {
            const std::string name = d[1].str() + "(";
            size_t n = 0;
            for (size_t at = body.find(name); at != std::string::npos; at = body.find(name, at + 1)) ++n;
            if (n == 1) {
                if (!fin.empty() && StartsWith(fin.back(), "; Function Attrs:")) fin.pop_back();
                continue;
            }
        }
        fin.push_back(l);
    }
    std::string o;
    for (size_t i = 0; i < fin.size(); ++i) {
        if (i) o += '\n';
        o += fin[i];
    }
    *out = o;
    return true;
}

bool ScratchRegister(const std::string& text, int reg, std::string* out, std::string* why) {
    std::vector<std::string> lines;
    for (size_t at = 0;;) {
        const size_t nl = text.find('\n', at);
        lines.push_back(text.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    const std::string sp = std::to_string(kSpace), r = std::to_string(reg);
    const std::string bindOld = "%dx.types.ResBind { i32 0, i32 0, i32 " + sp + ", i8 1 }, i32 0, i1 false)";
    const std::string bindNew = "%dx.types.ResBind { i32 " + r + ", i32 " + r + ", i32 " + sp + ", i8 1 }, i32 " + r +
                                ", i1 false)";
    const std::string recOld = std::string(kRab) + "* undef, !\"\", i32 " + sp + ", i32 0, i32 1, i32 11, ";
    const std::string recNew = std::string(kRab) + "* undef, !\"\", i32 " + sp + ", i32 " + r + ", i32 1, i32 11, ";
    static const std::regex kH(R"RX(^(  %sp\.h = call \S+ @dx\.op\.createHandle\(i32 57, i8 1, i32 \d+), i32 0, i1 false\)(.*)$)RX");
    int handles = 0, records = 0;
    for (auto& l : lines) {
        size_t k = 0;
        if (StartsWith(l, "  %sp.hb = call ") && (k = l.find(bindOld)) != std::string::npos) {
            l.replace(k, bindOld.size(), bindNew);
            ++handles;
        } else if (StartsWith(l, "  %sp.h = call ") &&
                   l.find("@dx.op.createHandle(i32 57, i8 1, i32 ") != std::string::npos) {
            std::smatch m;
            if (!std::regex_match(l, m, kH)) {
                *why = "the scratch buffer's handle has a shape the register move does not know";
                return false;
            }
            l = m[1].str() + ", i32 " + r + ", i1 false)" + m[2].str();
            ++handles;
        } else if (StartsWith(l, "!") && (k = l.find(recOld)) != std::string::npos) {
            l.replace(k, recOld.size(), recNew);
            ++records;
        }
    }
    if (handles != 1 || records != 1) {
        *why = "the scratch buffer was not found once (" + std::to_string(handles) + " handles, " +
               std::to_string(records) + " records) to move it to u" + r;
        return false;
    }
    std::string o;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i) o += '\n';
        o += lines[i];
    }
    *out = o;
    return true;
}

// split.py's instance_vs: the vertex shader before a split pixel shader,
// writing its SV_InstanceID to DXR_TIER11_INSTANCE at `row`.
bool InstanceVs(const std::string& text, int row, std::string* out, std::string* why) {
    static const std::regex kVs(R"RX(^!\d+ = !\{!"vs", i32 \d+, i32 \d+\})RX");
    bool vs = false;
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, kVs)) vs = true;
    if (!vs) { *why = "a pixel shader split after a stage that is not a vertex shader"; return false; }
    auto md = Md(text);
    const int ep = EntryId(text);
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry[2] == "null") { *why = "a vertex shader with no signature"; return false; }
    const auto sig = llm::SplitArgs(md[std::stoi(entry[2].substr(1))]);
    std::vector<std::string> ins, outs;
    if (sig[0] != "null") ins = llm::SplitArgs(md[std::stoi(sig[0].substr(1))]);
    if (sig[1] != "null") outs = llm::SplitArgs(md[std::stoi(sig[1].substr(1))]);
    int iid = -1;
    for (const auto& e : ins) {
        const auto f = llm::SplitArgs(md[std::stoi(e.substr(1))]);
        if (f[3] == "i8 2") iid = std::stoi(Field2(f[0]));
    }
    const int nxt = md.rbegin()->first + 1;
    auto n = [](int v) { return "!" + std::to_string(v); };
    std::vector<std::string> add = { n(nxt) + " = !{i32 0}", n(nxt + 1) + " = !{i32 3, i32 1}" };
    std::vector<std::string> ins2 = ins;
    if (iid < 0) {
        iid = (int)ins.size();
        add.push_back(n(nxt + 2) + " = !{i32 " + std::to_string(iid) + ", !\"SV_InstanceID\", i8 5, i8 2, " + n(nxt) +
                      ", i8 0, i32 1, i8 1, i32 " + std::to_string(SigRows(md, ins)) + ", i8 0, " + n(nxt + 1) + "}");
        ins2.push_back(n(nxt + 2));
    }
    const int oid = (int)outs.size();
    std::vector<std::string> outs2 = outs;
    outs2.push_back(n(nxt + 3));
    std::vector<std::string> sig2 = { n(nxt + 4), n(nxt + 5) };
    sig2.insert(sig2.end(), sig.begin() + 2, sig.end());
    add.push_back(n(nxt + 3) + " = !{i32 " + std::to_string(oid) + ", !\"" + kInstanceSemantic +
                  "\", i8 5, i8 0, " + n(nxt) + ", i8 1, i32 1, i8 1, i32 " + std::to_string(row) + ", i8 0, " +
                  n(nxt + 1) + "}");
    add.push_back(n(nxt + 4) + " = !{" + JoinArgs(ins2) + "}");
    add.push_back(n(nxt + 5) + " = !{" + JoinArgs(outs2) + "}");
    add.push_back(n(nxt + 6) + " = !{" + JoinArgs(sig2) + "}");
    std::vector<std::string> entry2(entry.begin(), entry.begin() + 2);
    entry2.push_back(n(nxt + 6));
    entry2.insert(entry2.end(), entry.begin() + 3, entry.end());
    // The dependence of outputs on inputs: stale now, and optional.
    std::vector<std::string> lines;
    for (const auto& l : llm::SplitLines(SetNode(text, ep, JoinArgs(entry2))))
        if (!StartsWith(l, "!dx.viewIdState = ")) lines.push_back(l);
    size_t fi = 0;
    while (fi < lines.size() && !StartsWith(lines[fi], "define void @")) ++fi;
    if (fi == lines.size()) { *why = "a vertex shader with no function"; return false; }
    size_t at = fi + 1;
    if (at < lines.size() && !lines[at].empty() && lines[at].back() == ':') ++at;
    lines.insert(lines.begin() + at, {
        "  %sp.vi = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(iid) +
            ", i32 0, i8 0, i32 undef)  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)",
        "  call void @dx.op.storeOutput.i32(i32 5, i32 " + std::to_string(oid) +
            ", i32 0, i8 0, i32 %sp.vi)  ; StoreOutput(outputSigId,rowIndex,colIndex,value)" });
    std::vector<std::string> adds;
    const std::pair<const char*, const char*> decls[] = {
        { "@dx.op.loadInput.i32(", "declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE" },
        { "@dx.op.storeOutput.i32(", "declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #RQNW" } };
    for (const auto& kd : decls) {
        bool declared = false;
        for (const auto& l : lines) if (StartsWith(l, "declare ") && l.find(kd.first) != std::string::npos) declared = true;
        if (!declared) {
            const std::string d = kd.second;
            adds.push_back("");
            adds.push_back("; Function Attrs: " + AttrText(d.substr(d.rfind(' ') + 1)));
            adds.push_back(d);
        }
    }
    size_t last = 0;
    for (size_t k = 0; k < lines.size(); ++k)
        if (StartsWith(lines[k], "declare ") || lines[k] == "}") last = k;
    lines.insert(lines.begin() + last + 1, adds.begin(), adds.end());
    std::string err;
    *out = ResolveAttrs(RStripNl(Join(lines)) + "\n" + Join(add) + "\n", &err);
    if (!err.empty()) { *why = err; return false; }
    return true;
}

// split.py's _hoist_inputs (0.101.0): a draw stage's loads of its inputs at
// constant places moved to the start of its function, out of the query region.
const std::regex& ConstInput() {
    static const std::regex r(R"RX(@dx\.op\.loadInput\.\w+\(i32 4, i32 \d+, i32 \d+, i8 \d+, i32 undef\))RX");
    return r;
}
std::string HoistInputs(const std::string& text, const std::set<std::string>& names) {
    std::vector<std::string> lines;
    for (size_t at = 0;;) {
        const size_t nl = text.find('\n', at);
        lines.push_back(text.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    static const std::regex kCall(R"RX(^  (%[\w.]+) = call )RX");
    std::vector<std::string> moved, rest;
    for (const auto& l : lines) {
        std::smatch m;
        if (std::regex_search(l, m, kCall) && names.count(m[1].str()) && std::regex_search(l, ConstInput()))
            moved.push_back(l);
        else
            rest.push_back(l);
    }
    size_t fi = 0;
    while (fi < rest.size() && !StartsWith(rest[fi], "define void @")) ++fi;
    if (fi == rest.size() || moved.size() != names.size()) return text;
    size_t at = fi + 1;
    if (at < rest.size() && !rest[at].empty() && rest[at].back() == ':') ++at;
    rest.insert(rest.begin() + at, moved.begin(), moved.end());
    std::string o;
    for (size_t i = 0; i < rest.size(); ++i) {
        if (i) o += '\n';
        o += rest[i];
    }
    return o;
}

SplitResult SplitAtQueryImpl(const std::string& text0, bool tightened, int vsRows, bool gsMode, bool tess) {
    SplitResult res;
    std::string text = text0;
    int psPos = -1, psPrim = -1, psInst = -1, instRow = 0, psKey = -1, keyA = -1, keyB = -1;
    bool perSample = false;
    // Behind a geometry shader (0.98.0) `vsRows` are its outputs' rows; behind
    // tessellation (0.99.0) the key has the triangle's domain points too.
    if (Pixel(text) && (gsMode || tess)) {
        if (!PsPrepareGs(text, vsRows, &psPos, &psKey, &instRow, &perSample, &res.error, tess, &keyA, &keyB))
            return res;
    } else if (Pixel(text) &&
               !PsPrepare(text, vsRows, &psPos, &psPrim, &psInst, &instRow, &perSample, &res.error)) {
        return res;
    }
    // A vertex shader (plan step 6 c): its key is its vertex, instance and draw.
    int vsVid = -1, vsIid = -1;
    if (!Pixel(text) && Vertex(text) && !VsPrepare(text, &vsVid, &vsIid, &res.error)) return res;
    res.instRow = instRow;
    llm::Module m(text);
    if (m.functions.size() != 1) { res.error = "a compute shader with more than one function"; return res; }
    const llm::Function& fn = m.functions[0];
    const auto types = SplitTypeNames(text);
    const bool ps = Pixel(text);
    const bool vs = !ps && Vertex(text);
    // A draw's stage (pixel 0.91.0, vertex plan step 6 c): the same split over
    // nodes, keyed by invocation.
    const bool draw = ps || vs;
    const std::string kind = ps ? "pixel" : "vertex";
    // The node's key dwords: behind tessellation (0.99.0) six more, the
    // triangle's domain points.
    const unsigned pskey = kPsKey + (tess ? 6u : 0u);
    static const std::regex kPs66(R"RX(^!\d+ = !\{!"(?:ps|vs)", i32 6, i32 ([6-9])\})RX");
    bool ps66 = false;
    if (draw)
        for (const auto& l : llm::SplitLines(text))
            if (std::regex_search(l, kPs66)) ps66 = true;
    const bool sm66 = SplitIsSm66(text) || ps66;
    unsigned nt[3] = { 64, 1, 1 };
    if (!draw && !NumThreads(text, nt, &res.error)) return res;
    const unsigned NT = nt[0] * nt[1] * nt[2];
    auto header = [&](const llm::Block& b) { return b.index >= 0 ? m.lines[(size_t)b.index] : std::string(); };

    std::vector<std::string> qblocks;
    const llm::Block* S = nullptr;
    size_t cut1 = 0;
    for (const auto& b : fn.blocks)
        for (size_t k = 0; k < b.instrs.size(); ++k)
            if (QueryOp(b.instrs[k].DxOp())) {
                if (!S) { S = &b; cut1 = k; }
                if (std::find(qblocks.begin(), qblocks.end(), b.label) == qblocks.end()) qblocks.push_back(b.label);
            }
    if (!S) { res.error = "no RayQuery in the shader"; return res; }
    auto dom = fn.Dominators();
    for (const auto& l : qblocks)
        if (!dom[l].count(S->label)) { res.error = "a query op the first query does not dominate"; return res; }
    auto pdom = PostDominators(fn);
    std::set<std::string> cands = pdom[qblocks[0]];
    for (const auto& l : qblocks) {
        std::set<std::string> x;
        for (const auto& c : cands) if (pdom[l].count(c)) x.insert(c);
        cands = x;
    }
    for (const auto& l : qblocks) cands.erase(l);
    std::string P;
    bool found = false;
    for (const auto& c : cands) {
        bool all = true;
        for (const auto& o : cands) if (!(o == c || pdom[c].count(o))) all = false;
        if (all) { P = c; found = true; }
    }
    if (!found) { res.error = "the query region has no single exit"; return res; }
    // Tightened first (0.89.0), and split again; refused if that moves nothing.
    auto retry = [&](const std::string& why) {
        if (!tightened) {
            const std::string t2 = Tighten(text);
            if (t2 != text) return SplitAtQueryImpl(t2, true, vsRows, gsMode, tess);
        }
        const std::string t3 = EndRegion(text);
        if (t3 != text) return SplitAtQueryImpl(t3, true, vsRows, gsMode, tess);
        SplitResult r;
        r.error = why;
        return r;
    };
    auto R = Reach(fn, S->label, &P);
    bool loopsBack = false;
    for (const auto& l : R) {
        const llm::Block* b = fn.FindBlock(l);
        for (const auto& s : b->Successors())
            if (s == S->label) loopsBack = true;
    }
    if (loopsBack) {
        // A loop wholly inside the region (0.90.0: a stepped search, which
        // searches again behind an opaque hit): the region starts at its
        // header, the whole loop in Q.
        const auto loops = fn.NaturalLoops();
        const llm::Loop* inner = nullptr;
        for (const auto& lp : loops) {
            if (!lp.body.count(S->label)) continue;
            bool sub = true;
            for (const auto& l : lp.body) if (!R.count(l)) sub = false;
            if (sub && (!inner || lp.body.size() < inner->body.size())) inner = &lp;
        }
        const llm::Block* hb = inner ? fn.FindBlock(inner->header) : nullptr;
        bool phis = false;
        if (hb) for (const auto& i : hb->instrs) if (i.isPhi) phis = true;
        if (!hb || phis || !R.count(hb->label) || inner->body.count(P))
            return retry("a query inside a loop, beside groupshared memory, barriers or wave ops");
        S = hb;
        cut1 = 0;
        R = Reach(fn, S->label, &P);
        for (const auto& l : qblocks)
            if (!dom[l].count(S->label)) { res.error = "a query op the first query does not dominate"; return res; }
    }
    for (const auto& l : R)
        if (!dom[l].count(S->label)) { res.error = "a block of the query region the query does not dominate"; return res; }
    // The query inside a loop (0.88.0): H, the header of the innermost loop
    // holding the query and its exit. B runs from P to the end or back to H,
    // and a thread at H resumes in the next round's A, which runs from H to
    // the query again: every round is A, Q, B.
    std::string loopH;
    if (Reach(fn, P, nullptr).count(S->label)) {
        const llm::Loop* best = nullptr;
        const auto loops = fn.NaturalLoops();
        for (const auto& lp : loops)
            if (lp.body.count(S->label) && lp.body.count(P) && (!best || lp.body.size() < best->body.size()))
                best = &lp;
        if (!best) { res.error = "the query is reached again after its exit, outside any loop"; return res; }
        loopH = best->header;
        if (loopH == P || (R.count(loopH) && loopH != S->label)) {
            res.error = "a query whose region ends at its loop's header";
            return res;
        }
    }
    const auto Bpart = Reach(fn, P, loopH.empty() ? nullptr : &loopH);
    bool overlap = Bpart.count(S->label) != 0;
    for (const auto& l : Bpart) if (R.count(l)) overlap = true;
    if (overlap) return retry("the query region is reached again after its exit");
    const llm::Block* Pb = fn.FindBlock(P);
    // B's edges back to H, one resume code each.
    std::vector<std::string> resume;
    std::set<std::string> hreg;
    if (!loopH.empty()) {
        for (const auto& b : fn.blocks) {
            const auto ss = b.Successors();
            if (Bpart.count(b.label) && std::find(ss.begin(), ss.end(), loopH) != ss.end()) resume.push_back(b.label);
            if (!R.count(b.label) && !Bpart.count(b.label) && dom[b.label].count(loopH)) hreg.insert(b.label);
        }
        hreg.insert(S->label);
    }
    auto resumeIndex = [&](const std::string& l) {
        return (int)(std::find(resume.begin(), resume.end(), l) - resume.begin());
    };
    auto isResume = [&](const std::string& l) { return resumeIndex(l) < (int)resume.size(); };

    std::map<const llm::Instr*, char> where;
    std::map<std::string, const llm::Instr*> defs;
    std::map<std::string, std::string> home;   // the block defining each value
    for (const auto& b : fn.blocks)
        for (size_t k = 0; k < b.instrs.size(); ++k) {
            const llm::Instr& i = b.instrs[k];
            char p;
            if (R.count(b.label)) p = (&b == S && k < cut1) ? 'A' : 'Q';
            else if (b.label == P) p = i.isPhi ? 'Q' : 'B';
            else if (Bpart.count(b.label)) p = 'B';
            else p = 'A';
            where[&i] = p;
            if (!i.result.empty()) { defs[i.result] = &i; home[i.result] = b.label; }
        }
    // A draw stage's inputs loaded at constant places inside the query region
    // (0.101.0): moved to the start of the function, and split again.
    {
        std::set<std::string> hoist;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.instrs)
                if (draw && where[&i] == 'Q' && i.DxOp() == 4 && !i.result.empty() &&
                    std::regex_search(i.body, ConstInput()))
                    hoist.insert(i.result);
        if (!hoist.empty()) {
            const std::string t2 = HoistInputs(text0, hoist);
            if (t2 != text0) return SplitAtQueryImpl(t2, tightened, vsRows, gsMode, tess);
        }
    }
    static const std::regex kWave(R"(dx\.op\.(wave|quad))");
    for (const auto& b : fn.blocks)
        for (const auto& i : b.instrs) {
            if (where[&i] != 'Q') continue;
            if (draw && PsOnly(i.DxOp())) {
                res.error = "a " + kind + " shader op inside the query region, which runs in compute (dx.op " +
                            std::to_string(i.DxOp()) + ")";
                return res;
            }
            const char* bad = nullptr;
            if (i.DxOp() == 80 || (!i.callee.empty() && std::regex_search(i.callee, kWave)))
                bad = "a barrier or wave op inside the query region";
            else if (i.body.find("addrspace(3)") != std::string::npos)
                bad = "groupshared memory inside the query region";
            if (bad) {
                // Between the query's ops, not in its body: tightened (0.89.0).
                if (!tightened) {
                    const std::string t2 = Tighten(text);
                    if (t2 != text) return SplitAtQueryImpl(t2, true, vsRows, gsMode, tess);
                }
                res.error = bad;
                return res;
            }
        }

    std::map<char, std::set<std::string>> rebuild;
    std::map<char, std::vector<std::string>> store, loads;
    std::map<char, std::vector<std::string>> carry;   // local arrays, by their alloca
    std::string err;
    // Made again in a later part rather than stored: a handle, a cbuffer
    // read, a thread or group id, an address in groupshared memory or in a
    // local array.
    // A mesh shader's payload, or an address in it (0.113.0): read-only, so
    // each part reads it itself.
    std::function<bool(const llm::Instr*)> payPtr = [&](const llm::Instr* d) -> bool {
        if (d->DxOp() == 170) return true;
        if (!StartsWith(d->body, "getelementptr ")) return false;
        const auto ops = SplitOperands(*d, types);
        if (ops.empty()) return false;
        auto jt = defs.find(ops[0]);
        return jt != defs.end() && payPtr(jt->second);
    };
    auto rebuildable = [&](const llm::Instr* d) {
        bool rb = RebuildOp(d->DxOp()) || payPtr(d);
        if (!rb && StartsWith(d->body, "extractvalue ")) {
            const auto ops = SplitOperands(*d, types);
            auto jt = ops.empty() ? defs.end() : defs.find(ops[0]);
            rb = RebuildOp((jt == defs.end() ? d : jt->second)->DxOp());
        }
        // A groupshared address is rebuilt (B holds the same arrays, given
        // back from the group area when B reads one A wrote).
        if (!rb && StartsWith(d->body, "getelementptr ") && d->body.find("addrspace(3)") != std::string::npos)
            rb = true;
        // And an address in a local array.
        if (!rb && (StartsWith(d->body, "getelementptr ") || StartsWith(d->body, "bitcast ")))
            for (const auto& o : SplitOperands(*d, types)) {
                auto jt = defs.find(o);
                if (jt != defs.end() && StartsWith(jt->second->body, "alloca ")) rb = true;
            }
        return rb;
    };
    // A pixel shader's B (0.91.0): its inputs, and pure arithmetic on what is
    // made again, are made again too.
    const std::set<std::string> pureCalls = draw ? Readnone(text) : std::set<std::string>();
    std::map<const llm::Instr*, bool> memoB;
    std::function<bool(const llm::Instr*)> rebuildableB = [&](const llm::Instr* d) -> bool {
        auto mt = memoB.find(d);
        if (mt != memoB.end()) return mt->second;
        memoB[d] = false;
        bool ok = rebuildable(d) || d->DxOp() == 4 || d->DxOp() == 90;
        if (!ok && (Pure(d->body) || (pureCalls.count(d->callee) && d->DxOp() >= 0 && !QueryOp(d->DxOp())))) {
            ok = true;
            for (const auto& o : SplitOperands(*d, types)) {
                auto jt = defs.find(o);
                if (jt != defs.end() && !rebuildableB(jt->second)) { ok = false; break; }
            }
        }
        memoB[d] = ok;
        return ok;
    };
    std::function<bool(const std::string&, char)> need = [&](const std::string& u, char Y) -> bool {
        auto it = defs.find(u);
        if (it == defs.end()) { err = "a value with no definition crosses the split: " + u; return false; }
        const llm::Instr* d = it->second;
        const char X = where[d];
        if (X == Y) return true;
        if (rebuild[Y].count(u) || std::find(loads[Y].begin(), loads[Y].end(), u) != loads[Y].end() ||
            std::find(carry[Y].begin(), carry[Y].end(), u) != carry[Y].end())
            return true;
        // A local array (0.86.0): the later part makes it again in its entry
        // block and fills it from the scratch buffer, A having copied it out.
        if (StartsWith(d->body, "alloca ")) {
            if (!AllocaShape(*d).ok) {
                err = "a local variable of a shape the split does not carry: " + d->body.substr(0, 60);
                return false;
            }
            carry[Y].push_back(u);
            return true;
        }
        const bool rb = (draw && Y == 'B') ? rebuildableB(d) : rebuildable(d);
        if (rb) {
            rebuild[Y].insert(u);
            for (const auto& o : SplitOperands(*d, types))
                if (defs.count(o) && !need(o, Y)) return false;
            return true;
        }
        const std::string t = TypeOf(*d);
        if (!Dwords(t)) { err = "a value of type " + (t.empty() ? std::string("None") : t) + " crosses the split: " + u; return false; }
        if (std::find(store[X].begin(), store[X].end(), u) == store[X].end()) store[X].push_back(u);
        loads[Y].push_back(u);
        return true;
    };
    // A path around the query that joins it at P (0.85.0): `if (c) { query }`
    // and on. Such an edge goes through a block of its own in A that stores
    // the alive flag 2 (Q skips the thread, B resumes it at P) and P's phi
    // values for that edge, so a P phi reads, in Q, only its incomings from
    // the query region.
    std::vector<std::string> around;
    const bool pRet = Pb->instrs.size() == 1 && StartsWith(Pb->instrs[0].body, "ret void");
    for (const auto& b : fn.blocks) {
        if (R.count(b.label) || b.label == P || Bpart.count(b.label) || pRet) continue;
        const auto ss = b.Successors();
        if (std::find(ss.begin(), ss.end(), P) != ss.end()) around.push_back(b.label);
    }
    auto aroundIndex = [&](const std::string& l) {
        return (int)(std::find(around.begin(), around.end(), l) - around.begin());
    };
    auto isAround = [&](const std::string& l) { return aroundIndex(l) < (int)around.size(); };
    auto opsOf = [&](const llm::Block& b, const llm::Instr& i) {
        std::vector<std::string> ops;
        if (!around.empty() && b.label == P && i.isPhi) {
            for (const auto& in : i.phiIncoming) {
                if (!R.count(in.second)) continue;
                const std::string n = llm::OperandName(in.first);
                if (!n.empty()) ops.push_back(n);
            }
        } else {
            ops = SplitOperands(i, types);
        }
        return ops;
    };
    for (const auto& b : fn.blocks)
        for (const auto& i : b.instrs) {
            const char Y = where[&i];
            if (Y == 'A') continue;
            for (const auto& u : opsOf(b, i))
                if (defs.count(u) && where[defs[u]] != Y && !need(u, Y)) { res.error = err; return res; }
        }
    bool helpers = false;
    if (ps) {
        // A derivative in B of a value loaded from a node: a helper lane has
        // none, so the quad would see its neighbour's zeros (0.91.0).
        std::set<std::string> tainted(loads['B'].begin(), loads['B'].end());
        bool grew = true;
        while (grew) {
            grew = false;
            for (const auto& b : fn.blocks)
                for (const auto& i : b.instrs) {
                    if (where[&i] != 'B' || i.result.empty() || tainted.count(i.result)) continue;
                    for (const auto& u : opsOf(b, i))
                        if (tainted.count(u)) { tainted.insert(i.result); grew = true; break; }
                }
        }
        // Then helper nodes (0.94.0): A writes its quad neighbours' nodes too,
        // from QuadReadAcross of their words, so a helper lane finds its own.
        for (const auto& b : fn.blocks)
            for (const auto& i : b.instrs) {
                if (where[&i] != 'B' || !PsQuad(i.DxOp())) continue;
                for (const auto& u : opsOf(b, i))
                    if (tainted.count(u)) helpers = true;
            }
    }

    // The loop (0.88.0). What B stores on a resume edge: H's phi values for
    // it, which B must have. What A reads inside the loop from before it:
    // pure values are hoisted to A's entry, anything else gets a phi at H, the
    // value itself on entering the loop and the stored one on a resume, so A
    // stores it at every exit. A's local arrays used in the loop are carried
    // from round to round.
    std::vector<const llm::Instr*> hphis;
    if (!loopH.empty())
        for (const auto& i : fn.FindBlock(loopH)->instrs) if (i.isPhi) hphis.push_back(&i);
    if (!hphis.empty() && fn.FindBlock(loopH) == S && cut1 < hphis.size()) {
        res.error = "a query among its loop header's phis";
        return res;
    }
    for (const auto& y : resume)
        for (const auto* i : hphis)
            for (const auto& in : i->phiIncoming) {
                const std::string n = llm::OperandName(in.first);
                if (in.second == y && !n.empty() && defs.count(n) && where[defs[n]] != 'B' && !need(n, 'B')) {
                    res.error = err;
                    return res;
                }
            }
    std::vector<std::string> hoist, outside, looparr;
    auto has = [](const std::vector<std::string>& v, const std::string& u) {
        return std::find(v.begin(), v.end(), u) != v.end();
    };
    std::function<bool(const std::string&)> hoistChain = [&](const std::string& u) -> bool {
        if (has(hoist, u)) return true;
        const llm::Instr* d = defs[u];
        for (const auto& o : SplitOperands(*d, types)) {
            if (!defs.count(o) || hreg.count(home[o]) || where[defs[o]] != 'A') continue;
            const bool al = StartsWith(defs[o]->body, "alloca ");
            if (!rebuildable(defs[o]) && !al) {
                res.error = "a value from before the loop the split cannot make again: " + o;
                return false;
            }
            if (!al && !hoistChain(o)) return false;
        }
        hoist.push_back(u);
        return true;
    };
    if (!loopH.empty()) {
        for (const auto& b : fn.blocks) {
            if (!hreg.count(b.label)) continue;
            for (size_t k = 0; k < b.instrs.size(); ++k) {
                if (&b == S && k >= cut1) break;
                const llm::Instr& i = b.instrs[k];
                if (b.label == loopH && i.isPhi) continue;
                for (const auto& u : SplitOperands(i, types)) {
                    if (!defs.count(u) || where[defs[u]] != 'A' || hreg.count(home[u])) continue;
                    const llm::Instr* d = defs[u];
                    if (StartsWith(d->body, "alloca ")) {
                        if (!AllocaShape(*d).ok) {
                            res.error = "a local variable of a shape the split does not carry: " + d->body.substr(0, 60);
                            return res;
                        }
                        if (!has(looparr, u)) looparr.push_back(u);
                    } else if (rebuildable(d)) {
                        if (!hoistChain(u)) return res;
                    } else if (!has(outside, u)) {
                        outside.push_back(u);
                    }
                }
            }
        }
        const std::vector<std::string> sa = store['A'];
        for (const auto& u : sa)
            if (!hreg.count(home[u]) && !has(outside, u) && !has(hoist, u) && !rebuildable(defs[u])) outside.push_back(u);
        for (const auto& u : outside) {
            const std::string t = TypeOf(*defs[u]);
            if (!Dwords(t)) {
                res.error = "a value of type " + (t.empty() ? std::string("None") : t) +
                            " from before the loop is read inside it: " + u;
                return res;
            }
            if (!has(store['A'], u)) store['A'].push_back(u);
        }
    }
    std::map<std::string, unsigned> field;
    unsigned K = 1;
    for (char X : { 'A', 'Q' })
        for (const auto& u : store[X]) { field[u] = K; K += (unsigned)Dwords(TypeOf(*defs[u])); }
    // Local arrays after the scalars, each element its dwords. Q copies one
    // out again when B reads it too.
    std::vector<std::string> carried, qout;
    for (char Y : { 'Q', 'B' })
        for (const auto& u : carry[Y]) {
            if (std::find(carried.begin(), carried.end(), u) != carried.end()) continue;
            carried.push_back(u);
            const AllocaShapeT s = AllocaShape(*defs[u]);
            field[u] = K;
            K += (std::max)(s.n, 1u) * (unsigned)Dwords(s.el);
        }
    if (helpers && !carried.empty()) {
        res.error = "a pixel shader taking a derivative after its query of a value carried across it, with a local "
                    "array carried too: its helper nodes take words, not arrays";
        return res;
    }
    // In a loop every part that uses a local array copies it in and out every
    // round (0.90.0): what one round's Q or B writes the next round's parts
    // read (a stepped query's last candidate, say).
    if (!loopH.empty())
        for (const auto& u : carried) if (!has(looparr, u)) looparr.push_back(u);
    for (const auto& u : looparr)
        if (!field.count(u)) {
            const AllocaShapeT s = AllocaShape(*defs[u]);
            field[u] = K;
            K += (std::max)(s.n, 1u) * (unsigned)Dwords(s.el);
        }
    for (const auto& u : carry['Q'])
        if (has(carry['B'], u) || has(looparr, u)) qout.push_back(u);
    // DXR_TIER11_SPLITPOISON=4, for the suite: Q does not copy out the local
    // arrays it may write, so B reads them as A left them.
    if (const char* p = std::getenv("DXR_TIER11_SPLITPOISON"))
        if (std::atoi(p) == 4) qout.clear();
    // H's phi values on each resume edge: a field per value B stores there.
    std::vector<std::string> rvals;
    for (const auto& y : resume)
        for (const auto* i : hphis)
            for (const auto& in : i->phiIncoming) {
                const std::string n = llm::OperandName(in.first);
                if (in.second == y && !n.empty() && defs.count(n) && !field.count(n) && !has(rvals, n)) {
                    const std::string t = TypeOf(*defs[n]);
                    if (!Dwords(t)) {
                        res.error = "a value of type " + (t.empty() ? std::string("None") : t) +
                                    " goes round the loop: " + n;
                        return res;
                    }
                    rvals.push_back(n);
                }
            }
    for (const auto& u : rvals) { field[u] = K; K += (unsigned)Dwords(TypeOf(*defs[u])); }
    // A pixel shader's query in a loop (0.95.0), split.py's outw: what B
    // outputs waits in the node for part F, the draw as made: a word saying B
    // finished, one saying it discarded, then each output component it writes.
    struct OutC { int sid, row, col; std::string ov, ty; };
    std::map<std::tuple<int, int, int>, unsigned> outw;
    std::vector<OutC> outs;
    unsigned wDone = 0, wDisc = 0;
    static const std::regex kStoreOut(
        R"RX(@dx\.op\.storeOutput\.(\w+)\(i32 5, i32 (\d+), i32 (-?\d+), i8 (\d+), (\w+) ([^)]+)\))RX");
    // An output A writes, before the query (0.96.0), waits in the node too: B
    // writes it first thing (its own writes after it, as in the shader), or
    // with the query in a loop part F does.
    bool aOut = false;
    if (draw)
        for (const auto& b : fn.blocks)
            for (const auto& i : b.instrs)
                if (where[&i] == 'A' && i.DxOp() == 5) aOut = true;
    if (draw && (!loopH.empty() || aOut)) {
        if (helpers && !loopH.empty()) {
            res.error = "a pixel shader with its query in a loop taking a derivative after it of a value carried "
                        "across it";
            return res;
        }
        if (!loopH.empty()) {
            wDone = K; wDisc = K + 1;
            K += 2;
        }
        static const std::regex kSo(R"RX(@dx\.op\.storeOutput\.(\w+)\(i32 5, i32 (\d+), i32 (-?\d+), i8 (\d+), (\w+) )RX");
        for (const auto& b : fn.blocks) {
            for (const auto& i : b.instrs) {
                if (i.DxOp() != 5 || !(where[&i] == 'A' || (!loopH.empty() && Bpart.count(b.label)))) continue;
                std::smatch m;
                if (!std::regex_search(i.body, m, kSo)) {
                    res.error = "a " + kind + " shader writing an output at a row computed at run time, with its "
                                "query in a loop";
                    return res;
                }
                const auto key = std::make_tuple(std::stoi(m[2].str()), std::stoi(m[3].str()), std::stoi(m[4].str()));
                if (!outw.count(key)) {
                    outw[key] = K++;
                    outs.push_back({ std::get<0>(key), std::get<1>(key), std::get<2>(key), m[1].str(), m[5].str() });
                }
            }
        }
    }

    // A mesh shader's query in a loop (0.106.0), split.py's msites: each mesh
    // op logged in the thread's record, a word per block saying its ops ran
    // and a field per operand computed at run time; part F runs them.
    struct MArg { std::string ty, v; int f; };   // f -1: a constant
    struct MSite { std::string head, tail; std::vector<MArg> args; };
    struct MGroup { std::string label; unsigned flag; std::vector<int> sites; };
    std::vector<MSite> msites;
    std::vector<MGroup> mgroups;
    bool meshOps = false;
    if (!loopH.empty())
        for (const auto& b : fn.blocks)
            for (const auto& i : b.instrs) {
                const int op = i.DxOp();
                if (op == 168 || op == 169 || op == 171 || op == 172 || op == 173) meshOps = true;
            }
    if (meshOps) {
        const auto loops = fn.NaturalLoops();
        static const std::regex kCall(R"RX(^(\s*call void @[\w.$]+\()(.*?)(\)(?:\s*;.*)?)$)RX");
        for (const auto& b : fn.blocks)
            for (const auto& i : b.instrs) {
                const int op = i.DxOp();
                if (op != 168 && op != 169 && op != 171 && op != 172 && op != 173) continue;
                if (where[&i] == 'Q') {
                    res.error = "a mesh shader op inside its query region, which runs in compute (dx.op " +
                                std::to_string(op) + ")";
                    return res;
                }
                for (const auto& lp : loops)
                    if (lp.body.count(b.label)) {
                        res.error = "a mesh output inside a loop of a mesh shader whose query is in a loop: each pass "
                                    "would write it again (the next part of plan step 6)";
                        return res;
                    }
                std::smatch call;
                if (!std::regex_match(i.line, call, kCall)) {
                    res.error = "a mesh output of a shape the log does not know";
                    return res;
                }
                if (mgroups.empty() || mgroups.back().label != b.label) {
                    const std::set<std::string> on = Reach(fn, b.label, nullptr);
                    for (const auto& g : mgroups)
                        if (on.count(g.label)) {
                            res.error = "mesh ops in an order the log cannot keep";
                            return res;
                        }
                    mgroups.push_back({ b.label, K, {} });
                    K += 1;
                }
                MSite site;
                site.head = call[1].str();
                site.tail = call[3].str();
                for (const auto& arg : llm::SplitArgs(call[2].str())) {
                    const size_t sp = arg.rfind(' ');
                    const std::string ty = arg.substr(0, sp), v = arg.substr(sp + 1);
                    if (!v.empty() && v[0] == '%') {
                        if (!Dwords(ty)) {
                            res.error = "a mesh op operand of type " + ty + " computed at run time";
                            return res;
                        }
                        site.args.push_back({ ty, v, (int)K });
                        K += (unsigned)Dwords(ty);
                    } else {
                        site.args.push_back({ ty, v, -1 });
                    }
                }
                const_cast<llm::Instr&>(i).line = "  call void @sp.mlog(i32 " + std::to_string(msites.size()) + ")";
                mgroups.back().sites.push_back((int)msites.size());
                msites.push_back(site);
            }
    }

    // Groupshared arrays B reads that A wrote.
    // A struct (0.110.0): an amplification shader's payload, saved a field at
    // a time through a constant getelementptr to it.
    struct Gs { std::string name, g, ty; unsigned n; std::string el; unsigned off; };
    std::vector<Gs> gs, saved;
    {
        static const std::regex kG(R"RX(^(@"[^"]+"|@[\w.$-]+) = (?:external )?addrspace\(3\) global (\[(\d+) x (i32|float|half|i16|double|i64)\]|i32|float|half|i16|double|i64))RX");
        static const std::regex kS(R"RX(^(@"[^"]+"|@[\w.$-]+) = (?:external )?addrspace\(3\) global (%"[^"]+"|%[\w.$-]+)[, ])RX");
        static const std::regex kT(R"RX(^(%"[^"]+"|%[\w.$-]+) = type \{ (.*) \}\s*$)RX");
        static const std::regex kF(R"RX(^(\[(\d+) x (i32|float|half|i16|double|i64)\]|i32|float|half|i16|double|i64)$)RX");
        static const std::regex kAny(R"RX(^@\S+ = .*addrspace\(3\) global)RX");
        std::map<std::string, std::string> structs;
        std::smatch gm;
        for (const auto& line : llm::SplitLines(text))
            if (std::regex_search(line, gm, kT) && !structs.count(gm[1].str())) structs[gm[1].str()] = gm[2].str();
        for (const auto& line : llm::SplitLines(text)) {
            if (std::regex_search(line, gm, kG)) {
                Gs x;
                x.name = x.g = gm[1].str();
                x.ty = gm[2].str();
                x.n = gm[3].matched ? (unsigned)std::stoul(gm[3].str()) : 0u;
                x.el = gm[4].matched ? gm[4].str() : gm[2].str();
                x.off = 0;
                gs.push_back(x);
            } else if (std::regex_search(line, gm, kS) && structs.count(gm[2].str())) {
                const std::string name = gm[1].str(), sty = gm[2].str();
                const auto fields = llm::SplitArgs(structs[sty]);
                for (size_t f = 0; f < fields.size(); ++f) {
                    std::smatch fm;
                    if (!std::regex_match(fields[f], fm, kF)) {
                        res.error = "a groupshared struct with a field of a shape the split does not save: " +
                                    line.substr(0, 80);
                        return res;
                    }
                    Gs x;
                    x.name = name;
                    x.g = "getelementptr inbounds (" + sty + ", " + sty + " addrspace(3)* " + name + ", i32 0, i32 " +
                          std::to_string(f) + ")";
                    x.ty = fm[1].str();
                    x.n = fm[2].matched ? (unsigned)std::stoul(fm[2].str()) : 0u;
                    x.el = fm[3].matched ? fm[3].str() : fm[1].str();
                    x.off = 0;
                    gs.push_back(x);
                }
            } else if (std::regex_search(line, kAny)) {
                res.error = "a groupshared variable of a shape the split does not save: " + line.substr(0, 80);
                return res;
            }
        }
    }
    unsigned G = 0;
    for (auto x : gs) {
        bool inA = false, inB = false;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.instrs) {
                if (i.body.find(x.name) == std::string::npos) continue;
                if (where[&i] == 'A') inA = true;
                if (where[&i] == 'B' || rebuild['B'].count(i.result)) inB = true;
            }
        // In a loop (0.88.0), every array A or B uses: every round's parts.
        if ((inA && inB) || (!loopH.empty() && (inA || inB))) {
            x.off = G;
            saved.push_back(x);
            G += (std::max)(x.n, 1u) * (unsigned)Dwords(x.el);
        }
    }

    int tmp = 0;
    auto fresh = [&](const char* p) { return "%sp." + std::string(p) + std::to_string(++tmp); };
    const std::string H = kHandle;
    auto rawLoad = [&](std::vector<std::string>& o, const std::string& off, const std::string& name) {
        const std::string r = fresh("r");
        o.push_back("  " + r + " = call " + kResRet + " @dx.op.rawBufferLoad.i32(i32 139, " + H + " %sp.h, i32 " +
                    off + ", i32 undef, i8 1, i32 4)  ; RawBufferLoad(srv,index,elementOffset,mask,alignment)");
        o.push_back("  " + name + " = extractvalue " + kResRet + " " + r + ", 0");
    };
    auto rawStore = [&](std::vector<std::string>& o, const std::string& off, const std::string& v) {
        o.push_back("  call void @dx.op.rawBufferStore.i32(i32 140, " + H + " %sp.h, i32 " + off + ", i32 undef, i32 " +
                    v + ", i32 undef, i32 undef, i32 undef, i8 1, i32 4)  ; RawBufferStore(uav,index,elementOffset,"
                    "value0,value1,value2,value3,mask,alignment)");
    };
    auto addr = [&](std::vector<std::string>& o, unsigned f) {
        const std::string a = fresh("a");
        o.push_back("  " + a + " = add i32 %sp.tb, " + std::to_string(4 * f));
        return a;
    };
    // Helper nodes (0.94.0): the words each block of A leaves its node with,
    // by field (0 the alive flag), made phis at sp.ajoin and written there.
    std::map<std::string, std::map<unsigned, std::string>> hblocks;
    std::map<unsigned, std::string>* hcol = nullptr;
    auto collect = [&](const std::string& label) {
        if (helpers) hcol = &hblocks[label];
    };
    auto put = [&](std::vector<std::string>& o, unsigned f, const std::string& v) {
        if (hcol) { (*hcol)[f] = v; return; }
        rawStore(o, f ? addr(o, f) : std::string("%sp.tb"), v);
    };
    auto toWords = [&](std::vector<std::string>& o, const std::string& u, const std::string& t) {
        std::vector<std::string> ws;
        if (t == "i32") { ws.push_back(u); return ws; }
        if (t == "float") { auto w = fresh("w"); o.push_back("  " + w + " = bitcast float " + u + " to i32"); ws.push_back(w); return ws; }
        if (t == "i1" || t == "i16") { auto w = fresh("w"); o.push_back("  " + w + " = zext " + t + " " + u + " to i32"); ws.push_back(w); return ws; }
        if (t == "half") {
            auto f = fresh("w"); o.push_back("  " + f + " = fpext half " + u + " to float");
            auto w = fresh("w"); o.push_back("  " + w + " = bitcast float " + f + " to i32");
            ws.push_back(w); return ws;
        }
        std::string v = u;
        if (t == "double") { v = fresh("w"); o.push_back("  " + v + " = bitcast double " + u + " to i64"); }
        auto lo = fresh("w"); o.push_back("  " + lo + " = trunc i64 " + v + " to i32");
        auto sh = fresh("w"); o.push_back("  " + sh + " = lshr i64 " + v + ", 32");
        auto hi = fresh("w"); o.push_back("  " + hi + " = trunc i64 " + sh + " to i32");
        ws.push_back(lo); ws.push_back(hi);
        return ws;
    };
    auto fromWords = [&](std::vector<std::string>& o, const std::string& u, const std::string& t,
                         const std::vector<std::string>& ws) {
        if (t == "i32") o.push_back("  " + u + " = add i32 " + ws[0] + ", 0");
        else if (t == "float") o.push_back("  " + u + " = bitcast i32 " + ws[0] + " to float");
        else if (t == "i1") o.push_back("  " + u + " = icmp ne i32 " + ws[0] + ", 0");
        else if (t == "i16") o.push_back("  " + u + " = trunc i32 " + ws[0] + " to i16");
        else if (t == "half") {
            auto f = fresh("w"); o.push_back("  " + f + " = bitcast i32 " + ws[0] + " to float");
            o.push_back("  " + u + " = fptrunc float " + f + " to half");
        } else {
            auto lo = fresh("w"); o.push_back("  " + lo + " = zext i32 " + ws[0] + " to i64");
            auto hi = fresh("w"); o.push_back("  " + hi + " = zext i32 " + ws[1] + " to i64");
            auto hs = fresh("w"); o.push_back("  " + hs + " = shl i64 " + hi + ", 32");
            if (t == "i64") o.push_back("  " + u + " = or i64 " + lo + ", " + hs);
            else {
                auto v = fresh("w"); o.push_back("  " + v + " = or i64 " + lo + ", " + hs);
                o.push_back("  " + u + " = bitcast i64 " + v + " to double");
            }
        }
    };
    auto handleOnly = [&](std::vector<std::string>& o) {
        if (sm66) {
            o.push_back("  %sp.hb = call " + H + " @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind { i32 0, "
                        "i32 0, i32 " + std::to_string(kSpace) + ", i8 1 }, i32 0, i1 false)  ; CreateHandleFromBinding("
                        "bind,index,nonUniformIndex)");
            o.push_back("  %sp.h = call " + H + " @dx.op.annotateHandle(i32 216, " + H + " %sp.hb, "
                        "%dx.types.ResourceProperties { i32 4107, i32 0 })  ; AnnotateHandle(res,props)  resource: "
                        "RWByteAddressBuffer");
        } else {
            o.push_back("  %sp.h = call " + H + " @dx.op.createHandle(i32 57, i8 1, i32 @UAVID@, i32 0, i1 false)  "
                        "; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)");
        }
    };
    auto computePrologue = [&](std::vector<std::string>& o) {
        rawLoad(o, "0", "%sp.gx");
        rawLoad(o, "4", "%sp.gy");
        rawLoad(o, "8", "%sp.gz");
        for (int c = 0; c < 3; ++c)
            o.push_back("  %sp.g" + std::to_string(c) + " = call i32 @dx.op.groupId.i32(i32 94, i32 " +
                        std::to_string(c) + ")  ; GroupId(component)");
        o.push_back("  %sp.fi = call i32 @dx.op.flattenedThreadIdInGroup.i32(i32 96)  ; FlattenedThreadIdInGroup()");
        for (const std::string& l : std::vector<std::string>{
                 "  %sp.l1 = mul i32 %sp.g2, %sp.gy", "  %sp.l2 = add i32 %sp.l1, %sp.g1",
                 "  %sp.l3 = mul i32 %sp.l2, %sp.gx", "  %sp.gl = add i32 %sp.l3, %sp.g0",
                 "  %sp.s1 = mul i32 %sp.gl, " + std::to_string(NT), "  %sp.sl = add i32 %sp.s1, %sp.fi",
                 "  %sp.s2 = mul i32 %sp.sl, " + std::to_string(4 * K), "  %sp.tb = add i32 %sp.s2, " + std::to_string(kHdr) })
            o.push_back(l);
        if (G)
            for (const std::string& l : std::vector<std::string>{
                     "  %sp.n1 = mul i32 %sp.gx, %sp.gy", "  %sp.n2 = mul i32 %sp.n1, %sp.gz",
                     "  %sp.n3 = mul i32 %sp.n2, " + std::to_string(4 * K * NT), "  %sp.n4 = add i32 %sp.n3, " + std::to_string(kHdr),
                     "  %sp.n5 = mul i32 %sp.gl, " + std::to_string(4 * G), "  %sp.gb = add i32 %sp.n4, %sp.n5" })
                o.push_back(l);
    };
    auto atomic = [&](std::vector<std::string>& o, const std::string& name, int code, const std::string& off,
                      const std::string& v) {
        o.push_back("  " + name + " = call i32 @dx.op.atomicBinOp.i32(i32 78, " + H + " %sp.h, i32 " +
                    std::to_string(code) + ", i32 " + off + ", i32 undef, i32 undef, i32 " + v +
                    ")  ; AtomicBinOp(handle,atomicOp,offset0,offset1,offset2,newValue)");
    };
    auto push = [](std::vector<std::string>& o, std::initializer_list<std::string> ls) {
        for (const auto& l : ls) o.push_back(l);
    };
    // DXR_TIER11_SPLITPOISON=8, for the suite: the key leaves out the
    // primitive (its hash in A and B, B's compare), so an invocation can take
    // another primitive's node at its pixel.
    const char* pz = std::getenv("DXR_TIER11_SPLITPOISON");
    const bool poison8 = pz && std::atoi(pz) == 8;
    // =9 (0.92.0): the same for the instance, so an invocation can take
    // another instance's node at its pixel and primitive.
    const bool poison9 = pz && std::atoi(pz) == 9;
    // =10 (0.93.0): the same for the draw, the command of an indirect draw.
    const bool poison10 = pz && std::atoi(pz) == 10;
    // =15 (0.98.0): the same for the emit behind a geometry shader.
    const bool poison15 = pz && std::atoi(pz) == 15;
    // =16 (0.99.0): the same for the triangle's domain points behind
    // tessellation, so a triangle can take another of its patch's nodes.
    const bool poison16 = pz && std::atoi(pz) == 16;
    // =17 (plan step 6 c): the same for a vertex shader's vertex, so a vertex
    // can take another's node of its instance and draw.
    const bool poison17 = vs && pz && std::atoi(pz) == 17;
    // A pixel shader's node (0.91.0), split.py's ps_prologue.
    auto psPrologue = [&](std::vector<std::string>& o, char which) {
        rawLoad(o, "4", "%sp.cap");
        rawLoad(o, "8", "%sp.mask");
        push(o, { "  %sp.m1 = shl i32 %sp.mask, 2", "  %sp.nb = add i32 %sp.m1, " + std::to_string(kHdr + 4) });
        const std::string stride = std::to_string(4 * (K + pskey));
        const std::string kf = std::to_string(4 * pskey);
        if (which == 'Q') {
            o.push_back("  %sp.tid = call i32 @dx.op.threadId.i32(i32 93, i32 0)  ; ThreadId(component)");
            o.push_back("  %sp.n1 = add i32 %sp.tid, 1");
            rawLoad(o, "0", "%sp.cnt");
            push(o, { "  %sp.q1 = icmp ult i32 %sp.n1, %sp.cnt", "  %sp.q2 = icmp ult i32 %sp.n1, %sp.cap",
                      "  %sp.q3 = and i1 %sp.q1, %sp.q2", "  %sp.n = select i1 %sp.q3, i32 %sp.n1, i32 0",
                      "  %sp.s1 = mul i32 %sp.n, " + stride, "  %sp.s2 = add i32 %sp.nb, %sp.s1",
                      "  %sp.tb = add i32 %sp.s2, " + kf });
            return;
        }
        if (which == 'A') {
            // Pass 0 counts the invocations, so the pool can be sized: the
            // mode at 12 is 1, and A does nothing else.
            rawLoad(o, "12", "%sp.mode");
            push(o, { "  %sp.cm = icmp eq i32 %sp.mode, 1", "  br i1 %sp.cm, label %sp.acount, label %sp.anode", "",
                      "sp.acount:" });
            // With helper nodes (0.94.0) an invocation writes 4.
            atomic(o, "%sp.c0", 0, "0", helpers ? "4" : "1");
            push(o, { "  ret void", "", "sp.anode:" });
        }
        const std::string li = "  ; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)";
        if (vs) {
            // A vertex shader's (plan step 6 c): its vertex and instance.
            o.push_back("  %sp.kx = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(vsVid) +
                        ", i32 0, i8 0, i32 undef)" + li);
            o.push_back("  %sp.ki = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(vsIid) +
                        ", i32 0, i8 0, i32 undef)" + li);
            push(o, { "  %sp.ky = add i32 0, 0", "  %sp.kp = add i32 0, 0", "  %sp.kq = add i32 0, 0" });
        } else {
            o.push_back("  %sp.px = call float @dx.op.loadInput.f32(i32 4, i32 " + std::to_string(psPos) +
                        ", i32 0, i8 0, i32 undef)" + li);
            o.push_back("  %sp.py = call float @dx.op.loadInput.f32(i32 4, i32 " + std::to_string(psPos) +
                        ", i32 0, i8 1, i32 undef)" + li);
        }
        if (vs) {
        } else if (psKey < 0) {
            o.push_back("  %sp.kp = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(psPrim) +
                        ", i32 0, i8 0, i32 undef)" + li);
            o.push_back("  %sp.ki = call i32 @dx.op.loadInput.i32(i32 4, i32 " + std::to_string(psInst) +
                        ", i32 0, i8 0, i32 undef)" + li);
            o.push_back("  %sp.kq = add i32 0, 0");
        } else {
            // Behind a geometry shader (0.98.0): its key, instance, primitive
            // and emit.
            for (const auto& c : { std::make_pair("kp", 1), std::make_pair("ki", 0), std::make_pair("kq", 2) })
                o.push_back(std::string("  %sp.") + c.first + " = call i32 @dx.op.loadInput.i32(i32 4, i32 " +
                            std::to_string(psKey) + ", i32 0, i8 " + std::to_string(c.second) + ", i32 undef)" + li);
        }
        o.push_back(perSample ? "  %sp.ks = call i32 @dx.op.sampleIndex.i32(i32 90)  ; SampleIndex()"
                              : "  %sp.ks = add i32 0, 0");
        // The draw (0.93.0): the command of an indirect draw, a root constant
        // at b0 in the split's space (0.94.0), set per command. Through the
        // pool's header (0.93.0) part B read it stale by a plain load on the
        // 1070 (222 to 658 pixels of the last command, barriers between the
        // commands notwithstanding), and by an atomic a helper lane reads
        // nothing defined; a constant is defined for every lane of the draw.
        if (sm66) {
            o.push_back("  %sp.cb0 = call " + H + " @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind { i32 0, "
                        "i32 0, i32 " + std::to_string(kSpace) + ", i8 2 }, i32 0, i1 false)  ; "
                        "CreateHandleFromBinding(bind,index,nonUniformIndex)");
            o.push_back("  %sp.cb = call " + H + " @dx.op.annotateHandle(i32 216, " + H + " %sp.cb0, "
                        "%dx.types.ResourceProperties { i32 13, i32 4 })  ; AnnotateHandle(res,props)  resource: CBuffer");
        } else {
            o.push_back("  %sp.cb = call " + H + " @dx.op.createHandle(i32 57, i8 2, i32 @CBVID@, i32 0, i1 false)  "
                        "; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)");
        }
        o.push_back("  %sp.cr = call %dx.types.CBufRet.i32 @dx.op.cbufferLoadLegacy.i32(i32 59, " + H +
                    " %sp.cb, i32 0)  ; CBufferLoadLegacy(handle,regIndex)");
        o.push_back("  %sp.kd = extractvalue %dx.types.CBufRet.i32 %sp.cr, 0");
        if (!vs) push(o, { "  %sp.kx = fptoui float %sp.px to i32", "  %sp.ky = fptoui float %sp.py to i32" });
        push(o, { poison17 ? "  %sp.k1 = mul i32 0, 73856093" : "  %sp.k1 = mul i32 %sp.kx, 73856093",
                  "  %sp.k2 = mul i32 %sp.ky, 19349663",
                  "  %sp.k3 = xor i32 %sp.k1, %sp.k2",
                  poison8 ? "  %sp.k4 = xor i32 %sp.k3, 0" : "  %sp.k4 = xor i32 %sp.k3, %sp.kp",
                  poison9 ? "  %sp.k6 = mul i32 0, 83492791" : "  %sp.k6 = mul i32 %sp.ki, 83492791",
                  "  %sp.k7 = xor i32 %sp.k4, %sp.k6",
                  poison10 ? "  %sp.k8 = mul i32 0, 50331653" : "  %sp.k8 = mul i32 %sp.kd, 50331653",
                  "  %sp.k9 = xor i32 %sp.k7, %sp.k8",
                  poison15 ? "  %sp.k10 = mul i32 0, 12582917" : "  %sp.k10 = mul i32 %sp.kq, 12582917",
                  "  %sp.k11 = xor i32 %sp.k9, %sp.k10" });
        std::vector<std::string> keys = { "%sp.kx", "%sp.ky", "%sp.kp", "%sp.ks", "%sp.ki", "%sp.kd", "%sp.kq" };
        std::string last = "%sp.k11";
        if (tess) {
            // Behind tessellation (0.99.0): the triangle's domain points.
            static const unsigned kMul[6] = { 40503u, 92821u, 69069u, 1103515245u, 134775813u, 22695477u };
            for (int t = 0; t < 6; ++t)
                o.push_back("  %sp.kt" + std::to_string(t) + " = call i32 @dx.op.loadInput.i32(i32 4, i32 " +
                            std::to_string(t < 3 ? keyA : keyB) + ", i32 0, i8 " + std::to_string(t % 3) +
                            ", i32 undef)" + li);
            // Their part of the hash apart (kw5), for helper nodes: a
            // neighbour's hash is its own x and y with the rest as the lane's.
            for (int t = 0; t < 6; ++t) {
                const std::string ts = std::to_string(t);
                o.push_back("  %sp.kz" + ts + " = mul i32 " + (poison16 ? std::string("0") : "%sp.kt" + ts) + ", " +
                            std::to_string(kMul[t]));
            }
            o.push_back("  %sp.kw1 = xor i32 %sp.kz0, %sp.kz1");
            for (int t = 2; t < 6; ++t)
                o.push_back("  %sp.kw" + std::to_string(t) + " = xor i32 %sp.kw" + std::to_string(t - 1) + ", %sp.kz" +
                            std::to_string(t));
            o.push_back("  %sp.kwk = xor i32 %sp.k11, %sp.kw5");
            last = "%sp.kwk";
            for (int t = 0; t < 6; ++t) keys.push_back("%sp.kt" + std::to_string(t));
        }
        push(o, { "  %sp.kh = and i32 " + last + ", %sp.mask", "  %sp.k5 = shl i32 %sp.kh, 2",
                  "  %sp.ho = add i32 %sp.k5, " + std::to_string(kHdr) });
        const int nkeys = (int)keys.size();
        const std::string nextOff = std::to_string(4 * nkeys);
        // The lookup, its names through `n` (0.95.0): B's are sp.bl, sp.tb and so
        // on; a later round's A finds its node the same way.
        auto find = [&](const std::string& entry, const std::function<std::string(const char*)>& n) {
            rawLoad(o, "%sp.ho", "%" + n("f0"));
            push(o, { "  br label %" + n("bl"), "", n("bl") + ":",
                      "  %" + n("bn") + " = phi i32 [ %" + n("f0") + ", %" + entry + " ], [ %" + n("bx") + ", %" +
                          n("bc") + " ]",
                      "  %" + n("be") + " = icmp eq i32 %" + n("bn") + ", -1",
                      "  br i1 %" + n("be") + ", label %" + n("bz") + ", label %" + n("bk"), "", n("bk") + ":",
                      "  %" + n("s1") + " = mul i32 %" + n("bn") + ", " + stride,
                      "  %" + n("nd") + " = add i32 %sp.nb, %" + n("s1") });
            std::vector<std::string> eqs;
            for (int k = 0; k < nkeys; ++k) {
                const std::string a = fresh("a");
                o.push_back("  " + a + " = add i32 %" + n("nd") + ", " + std::to_string(4 * k));
                const std::string w = fresh("l");
                rawLoad(o, a, w);
                const std::string e = fresh("k");
                o.push_back("  " + e + " = icmp eq i32 " + w + ", " + keys[k]);
                eqs.push_back(e);
            }
            const std::string primEq = poison8 ? std::string("true") : eqs[2];
            const std::string instEq = poison9 ? std::string("true") : eqs[4];
            const std::string drawEq = poison10 ? std::string("true") : eqs[5];
            const std::string emitEq = poison15 ? std::string("true") : eqs[6];
            push(o, { "  %" + n("e1") + " = and i1 " + (poison17 ? std::string("true") : eqs[0]) + ", " + eqs[1],
                      "  %" + n("e2") + " = and i1 %" + n("e1") + ", " + primEq,
                      "  %" + n("e3") + " = and i1 %" + n("e2") + ", " + eqs[3],
                      "  %" + n("e4") + " = and i1 %" + n("e3") + ", " + instEq,
                      "  %" + n("e5") + " = and i1 %" + n("e4") + ", " + drawEq,
                      "  %" + n("e6") + " = and i1 %" + n("e5") + ", " + emitEq });
            for (int k = 7; k < nkeys; ++k)
                o.push_back("  %" + n(("e" + std::to_string(k)).c_str()) + " = and i1 %" +
                            n(("e" + std::to_string(k - 1)).c_str()) + ", " + (poison16 ? std::string("true") : eqs[k]));
            push(o, { "  br i1 %" + n(("e" + std::to_string(nkeys - 1)).c_str()) + ", label %" + n("bz") +
                          ", label %" + n("bc"), "", n("bc") + ":" });
            const std::string a = fresh("a");
            o.push_back("  " + a + " = add i32 %" + n("nd") + ", " + nextOff);
            rawLoad(o, a, "%" + n("bx"));
            push(o, { "  br label %" + n("bl"), "", n("bz") + ":",
                      "  %" + n("bf") + " = phi i32 [ 0, %" + n("bl") + " ], [ %" + n("bn") + ", %" + n("bk") + " ]",
                      "  %" + n("s3") + " = mul i32 %" + n("bf") + ", " + stride,
                      "  %" + n("s4") + " = add i32 %sp.nb, %" + n("s3"),
                      "  %" + n("tb") + " = add i32 %" + n("s4") + ", " + kf });
        };
        if (which == 'A') {
            // A query in a loop (0.95.0): round 0 allocates the node, a later
            // round finds it by key, as B does, and resumes from it.
            const bool inLoop = !loopH.empty();
            const std::string tb = inLoop ? "%sp.tba" : "%sp.tb";
            if (inLoop) {
                rawLoad(o, "24", "%sp.rnd");
                push(o, { "  %sp.rn0 = icmp eq i32 %sp.rnd, 0",
                          "  br i1 %sp.rn0, label %sp.analloc, label %sp.anfind", "", "sp.analloc:" });
            }
            atomic(o, "%sp.n0", 0, "0", helpers ? "4" : "1");
            push(o, { "  %sp.ok = icmp ult i32 %sp.n0, %sp.cap", "  %sp.n = select i1 %sp.ok, i32 %sp.n0, i32 %sp.cap",
                      "  %sp.s1 = mul i32 %sp.n, " + stride, "  %sp.nd = add i32 %sp.nb, %sp.s1",
                      "  " + tb + " = add i32 %sp.nd, " + kf });
            for (int k = 0; k < nkeys; ++k) {
                const std::string a = fresh("a");
                o.push_back("  " + a + " = add i32 %sp.nd, " + std::to_string(4 * k));
                rawStore(o, a, keys[k]);
            }
            // A node past the pool's end is never linked: its head is a spare
            // dword of the header.
            o.push_back("  %sp.hl = select i1 %sp.ok, i32 %sp.ho, i32 20");
            atomic(o, "%sp.hp", 8, "%sp.hl", "%sp.n");
            const std::string a = fresh("a");
            o.push_back("  " + a + " = add i32 %sp.nd, " + nextOff);
            rawStore(o, a, "%sp.hp");
            if (inLoop) {
                push(o, { "  br label %sp.anj", "", "sp.anfind:" });
                find("sp.anfind", [](const char* x) { return std::string("sp.af") + x; });
                push(o, { "  br label %sp.anj", "", "sp.anj:",
                          "  %sp.tb = phi i32 [ %sp.tba, %sp.analloc ], [ %sp.aftb, %sp.afbz ]" });
            }
            return;
        }
        // B (and F, 0.95.0): walk the list for the node of this pixel,
        // primitive, sample, instance and draw.
        find("sp.bentry", [](const char* x) { return std::string("sp.") + x; });
    };
    auto prologue = [&](std::vector<std::string>& o, char which) {
        handleOnly(o);
        if (draw) psPrologue(o, which);
        else computePrologue(o);
    };
    auto rebuilt = [&](std::vector<std::string>& o, char Y) {
        for (const auto& b : fn.blocks)
            for (const auto& i : b.instrs)
                if (!i.result.empty() && rebuild[Y].count(i.result)) o.push_back(i.line);
    };
    auto loadAll = [&](std::vector<std::string>& o, char Y) {
        for (const auto& u : loads[Y]) {
            const std::string t = TypeOf(*defs[u]);
            std::vector<std::string> ws;
            for (int d = 0; d < Dwords(t); ++d) {
                const std::string w = fresh("l");
                rawLoad(o, addr(o, field[u] + (unsigned)d), w);
                ws.push_back(w);
            }
            fromWords(o, u, t, ws);
        }
    };
    // Value u's field, loaded under another name.
    auto loadAs = [&](std::vector<std::string>& o, const std::string& u, const std::string& name) {
        const std::string t = TypeOf(*defs[u]);
        std::vector<std::string> ws;
        for (int d = 0; d < Dwords(t); ++d) {
            const std::string w = fresh("l");
            rawLoad(o, addr(o, field[u] + (unsigned)d), w);
            ws.push_back(w);
        }
        fromWords(o, name, t, ws);
    };
    // One array (or scalar, n 0) between memory and the scratch buffer at
    // base + 4 * off, each element its dwords: out from memory, else in.
    // `strided`: thread fi takes elements fi, fi + NT, ... (a group's copy
    // in); otherwise every element. Returns the block it leaves the code in.
    auto copyArray = [&](std::vector<std::string>& o, bool out, std::string pred, const std::string& base,
                         const std::string& g, const std::string& ty, unsigned n, const std::string& el,
                         unsigned off, bool strided, bool asp) {
        const int dw = Dwords(el);
        const std::string al = std::to_string(Align(el));
        const std::string pty = el + (asp ? " addrspace(3)" : "") + "*";
        auto wordsAt = [&](const std::string& a) {
            std::vector<std::string> ats = { a };
            for (int k = 1; k < dw; ++k) {
                auto ak = fresh("a");
                o.push_back("  " + ak + " = add i32 " + a + ", " + std::to_string(4 * k));
                ats.push_back(ak);
            }
            return ats;
        };
        auto move = [&](const std::string& p, const std::string& a) {
            if (out) {
                auto v = fresh("x");
                o.push_back("  " + v + " = load " + el + ", " + pty + " " + p + ", align " + al);
                auto ats = wordsAt(a);
                auto ws = toWords(o, v, el);
                for (size_t k = 0; k < ats.size() && k < ws.size(); ++k) rawStore(o, ats[k], ws[k]);
            } else {
                std::vector<std::string> ws;
                for (const auto& at : wordsAt(a)) { auto w = fresh("l"); rawLoad(o, at, w); ws.push_back(w); }
                auto v = fresh("x");
                fromWords(o, v, el, ws);
                o.push_back("  store " + el + " " + v + ", " + pty + " " + p + ", align " + al);
            }
        };
        if (!n) {
            auto a = fresh("a");
            o.push_back("  " + a + " = add i32 " + base + ", " + std::to_string(4 * off));
            move(g, a);
            return pred;
        }
        const std::string lab = fresh("c").substr(1);
        const std::string start = strided ? "%sp.fi" : "0";
        const unsigned step = strided ? NT : 1;
        if (strided) {
            auto c0 = fresh("k"); o.push_back("  " + c0 + " = icmp ult i32 %sp.fi, " + std::to_string(n));
            o.push_back("  br i1 " + c0 + ", label %" + lab + ", label %" + lab + ".done");
        } else {
            o.push_back("  br label %" + lab);
        }
        o.push_back("");
        o.push_back(lab + ":");
        auto i = fresh("i");
        auto inx = fresh("i");
        o.push_back("  " + i + " = phi i32 [ " + start + ", %" + pred + " ], [ " + inx + ", %" + lab + " ]");
        auto p = fresh("p");
        o.push_back("  " + p + " = getelementptr " + ty + ", " + ty + (asp ? " addrspace(3)" : "") + "* " + g +
                    ", i32 0, i32 " + i);
        std::string q;
        if (dw == 1) {
            q = fresh("a"); o.push_back("  " + q + " = add i32 " + i + ", " + std::to_string(off));
        } else {
            auto m = fresh("a"); o.push_back("  " + m + " = mul i32 " + i + ", " + std::to_string(dw));
            q = fresh("a"); o.push_back("  " + q + " = add i32 " + m + ", " + std::to_string(off));
        }
        auto q2 = fresh("a"); o.push_back("  " + q2 + " = shl i32 " + q + ", 2");
        auto a = fresh("a"); o.push_back("  " + a + " = add i32 " + base + ", " + q2);
        move(p, a);
        o.push_back("  " + inx + " = add i32 " + i + ", " + std::to_string(step));
        auto c = fresh("k"); o.push_back("  " + c + " = icmp ult i32 " + inx + ", " + std::to_string(n));
        o.push_back("  br i1 " + c + ", label %" + lab + ", label %" + lab + ".done");
        o.push_back("");
        o.push_back(lab + ".done:");
        return lab + ".done";
    };
    auto gsCopy = [&](std::vector<std::string>& o, bool out, std::string pred) {
        for (const auto& x : saved) pred = copyArray(o, out, pred, "%sp.gb", x.g, x.ty, x.n, x.el, x.off, !out, true);
        return pred;
    };
    // The thread's local arrays `which` (allocas) between the array and its
    // fields in the scratch buffer.
    auto localCopy = [&](std::vector<std::string>& o, bool out, std::string pred,
                         const std::vector<std::string>& which) {
        for (const auto& u : which) {
            const AllocaShapeT s = AllocaShape(*defs[u]);
            pred = copyArray(o, out, pred, "%sp.tb", u, s.ty, s.n, s.el, field[u], false, false);
        }
        return pred;
    };
    const std::string barrier = "  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)";

    // A path that leaves part A for a return without the query (an early
    // return) joins the query's path at sp.ajoin instead, so every thread of
    // the group takes A's barrier; it leaves the alive flag 0, so Q and B
    // return for it, as the original did.
    // `v`, then the loop's local arrays it lacks.
    auto withLoop = [&](std::vector<std::string> v) {
        for (const auto& u : looparr) if (!has(v, u)) v.push_back(u);
        return v;
    };
    // A path that joins past P (0.87.0), the else of an `if` holding the
    // query: through a block of its own in A storing alive 3 + k, then B
    // resumes it at that block, T, through a block standing in for the A
    // block in T's phis.
    std::set<std::string> leave;
    std::vector<std::pair<std::string, std::string>> past;   // (the A block, the B block it goes to)
    for (const auto& b : fn.blocks) {
        if (R.count(b.label) || b.label == P || Bpart.count(b.label)) continue;
        for (const auto& s : b.Successors()) {
            if (s == P && isAround(b.label)) continue;
            if (s != P && !Bpart.count(s)) continue;
            const llm::Block* t = fn.FindBlock(s);
            if (t && t->instrs.size() == 1 && StartsWith(t->instrs[0].body, "ret void")) {
                leave.insert(s);
            } else if (s != P && std::find(past.begin(), past.end(), std::make_pair(b.label, s)) == past.end()) {
                past.push_back({ b.label, s });
            } else {
                res.error = "a path around the query that rejoins where it cannot resume";
                return res;
            }
        }
    }
    auto relabel = [](std::string line, const std::string& from, const std::string& to) {
        const std::string pat = "label " + from;
        const std::string rep = "label " + to;
        for (size_t at = line.find(pat); at != std::string::npos; at = line.find(pat, at)) {
            const size_t e = at + pat.size();
            if (e < line.size() && (std::isalnum((unsigned char)line[e]) || std::strchr("_.$-", line[e]))) {
                at = e;
                continue;
            }
            line.replace(at, pat.size(), rep);
            at += rep.size();
        }
        return line;
    };
    auto retarget = [&](std::string line, const llm::Block& b) {
        for (const auto& s : leave) line = relabel(line, s, "%sp.ajoin");
        if (isAround(b.label)) line = relabel(line, P, "%sp.lv" + std::to_string(aroundIndex(b.label)));
        for (size_t k = 0; k < past.size(); ++k)
            if (past[k].first == b.label) line = relabel(line, past[k].second, "%sp.lx" + std::to_string(k));
        return line;
    };
    // The edge k past P: alive 3 + k, and what B reads from A that this edge
    // reaches (a value it does not reach is not read on this path).
    auto pastBlock = [&](size_t k, std::vector<std::string>& o) {
        const std::string& x = past[k].first;
        o.push_back("sp.lx" + std::to_string(k) + ":");
        collect("sp.lx" + std::to_string(k));
        put(o, 0, std::to_string(3 + k));
        for (const auto& u : store['A']) {
            if (!has(loads['B'], u) && !has(outside, u)) continue;
            if (!dom[x].count(home[u])) continue;
            auto ws = toWords(o, u, TypeOf(*defs[u]));
            for (size_t d = 0; d < ws.size(); ++d) put(o, field[u] + (unsigned)d, ws[d]);
        }
        hcol = nullptr;
        localCopy(o, true, "sp.lx" + std::to_string(k), withLoop(carry['B']));
        o.push_back("  br label %sp.ajoin");
        o.push_back("");
    };
    // The edge from `b` around the query to P: alive 2, what B reads from A,
    // and P's phis as that edge gives them.
    auto leaveBlock = [&](const llm::Block& b, std::vector<std::string>& o) -> bool {
        o.push_back("sp.lv" + std::to_string(aroundIndex(b.label)) + ":");
        collect("sp.lv" + std::to_string(aroundIndex(b.label)));
        put(o, 0, "2");
        for (const auto& u : store['A']) {
            if (!has(loads['B'], u) && !has(outside, u)) continue;
            if (!dom[b.label].count(home[u])) continue;   // not read on this path: past it, pastBlock's edge
            auto ws = toWords(o, u, TypeOf(*defs[u]));
            for (size_t d = 0; d < ws.size(); ++d) put(o, field[u] + (unsigned)d, ws[d]);
        }
        for (const auto& u : store['Q']) {
            const llm::Instr* d = defs[u];
            if (home[u] != P || !d->isPhi) {
                res.error = "a value of the query region B reads is not a phi where it rejoins: " + u;
                return false;
            }
            std::string v;
            for (const auto& in : d->phiIncoming)
                if (in.second == b.label) { v = in.first; break; }
            while (!v.empty() && v.back() == ' ') v.pop_back();
            while (!v.empty() && v.front() == ' ') v.erase(v.begin());
            auto ws = toWords(o, v, TypeOf(*d));
            for (size_t k = 0; k < ws.size(); ++k) put(o, field[u] + (unsigned)k, ws[k]);
        }
        hcol = nullptr;
        localCopy(o, true, "sp.lv" + std::to_string(aroundIndex(b.label)), withLoop(carry['B']));
        o.push_back("  br label %sp.ajoin");
        o.push_back("");
        return true;
    };
    // A block header's "; preds =" comment can name a block Q does not have
    // (the entry, one around the query), which the normaliser would take for
    // a reference: Q's headers go without.
    auto bare = [](std::string h) {
        h = h.substr(0, h.find(';'));
        while (!h.empty() && (h.back() == ' ' || h.back() == '\t')) h.pop_back();
        return h;
    };

    // A line of part A (split.py's a_line): an output it writes (0.96.0) goes
    // to its word in the node, B or F writing it later.
    // A mesh op logged (0.106.0, split.py's mlog): its block's word set, each
    // operand computed at run time in its field.
    auto mlog = [&](std::vector<std::string>& o, const std::string& line) {
        static const std::regex kLog(R"RX(^  call void @sp\.mlog\(i32 (\d+)\)$)RX");
        std::smatch m;
        if (!std::regex_match(line, m, kLog)) return false;
        const int n = std::stoi(m[1].str());
        for (const auto& g : mgroups)
            if (g.sites[0] == n) rawStore(o, addr(o, g.flag), "1");
        for (const auto& a : msites[n].args)
            if (a.f >= 0) {
                const auto ws = toWords(o, a.v, a.ty);
                for (size_t d = 0; d < ws.size(); ++d) rawStore(o, addr(o, (unsigned)a.f + (unsigned)d), ws[d]);
            }
        return true;
    };
    auto aLine = [&](std::vector<std::string>& o, const std::string& line) {
        if (mlog(o, line)) return;
        std::smatch m;
        if (aOut && std::regex_search(line, m, kStoreOut)) {
            std::string v = m[6].str();
            while (!v.empty() && v.back() == ' ') v.pop_back();
            while (!v.empty() && v.front() == ' ') v.erase(v.begin());
            const auto ws = toWords(o, v, m[5].str());
            rawStore(o, addr(o, outw[std::make_tuple(std::stoi(m[2].str()), std::stoi(m[3].str()),
                                                     std::stoi(m[4].str()))]), ws[0]);
            return;
        }
        o.push_back(line);
    };
    // --- A ---
    const unsigned rc0 = 3 + (unsigned)past.size();   // the first resume code
    auto trim = [](std::string v) {
        while (!v.empty() && v.back() == ' ') v.pop_back();
        while (!v.empty() && v.front() == ' ') v.erase(v.begin());
        return v;
    };
    // A in a loop (0.88.0): its own entry, holding the local arrays, the
    // prologue and the pure values the loop reads from before it, then the
    // round: the first enters at the shader's entry, a later one copies
    // groupshared memory in and resumes each thread a resume edge left at H,
    // through a block standing in for that edge in H's phis.
    auto loopA = [&](std::vector<std::string>& o) -> bool {
        std::vector<std::string> byLen = outside;
        std::stable_sort(byLen.begin(), byLen.end(),
                         [](const std::string& x, const std::string& y) { return x.size() > y.size(); });
        auto ren = [&](const std::string& line) {
            if (byLen.empty()) return line;
            std::string r;
            size_t i = 0;
            while (i < line.size()) {
                bool hit = false;
                if (line[i] == '%')
                    for (const auto& u : byLen) {
                        if (line.compare(i, u.size(), u) != 0) continue;
                        const size_t e = i + u.size();
                        if (e < line.size() && (std::isalnum((unsigned char)line[e]) || std::strchr("_.$-", line[e])))
                            continue;
                        r += "%sp.h." + u.substr(1);
                        i = e;
                        hit = true;
                        break;
                    }
                if (!hit) r += line[i++];
            }
            return r;
        };
        std::set<const llm::Instr*> skip;
        for (const auto& u : hoist) skip.insert(defs[u]);
        std::vector<const llm::Instr*> allocas;
        for (const auto& b : fn.blocks)
            for (const auto& i : b.instrs)
                if (StartsWith(i.body, "alloca ")) { allocas.push_back(&i); skip.insert(&i); }
        o.push_back("sp.aentry:");
        for (const auto* i : allocas) o.push_back(i->line);
        prologue(o, 'A');
        for (const auto& u : hoist) o.push_back(defs[u]->line);
        // A pixel shader's round is at 24 (0.95.0): 12 is its count mode.
        rawLoad(o, draw ? "24" : "12", "%sp.rd");
        for (const char* l : { "  %sp.rc = icmp eq i32 %sp.rd, 0", "  br i1 %sp.rc, label %sp.afirst, label %sp.aresume",
                               "", "sp.afirst:" })
            o.push_back(l);
        rawStore(o, "%sp.tb", "0");
        for (const auto& g : mgroups) rawStore(o, addr(o, g.flag), "0");
        const llm::Block& entry = fn.blocks[0];
        const std::string elab = entry.index >= 0 ? entry.label.substr(1) : std::string("sp.a0");
        o.push_back("  br label %" + elab);
        o.push_back("");
        o.push_back("sp.aresume:");
        if (!saved.empty()) {
            gsCopy(o, false, "sp.aresume");
            o.push_back(barrier);
        }
        rawLoad(o, "%sp.tb", "%sp.al");
        {
            std::string sw = "  switch i32 %sp.al, label %sp.ajoin [ ";
            for (size_t k = 0; k < resume.size(); ++k)
                sw += (k ? " " : "") + std::string("i32 ") + std::to_string(rc0 + k) + ", label %sp.ares" + std::to_string(k);
            o.push_back(sw + " ]");
        }
        std::vector<std::string> apred;
        for (size_t k = 0; k < resume.size(); ++k) {
            o.push_back("");
            o.push_back("sp.ares" + std::to_string(k) + ":");
            std::set<std::string> got;
            for (const auto* i : hphis)
                for (const auto& in : i->phiIncoming) {
                    const std::string n = llm::OperandName(in.first);
                    if (in.second == resume[k] && !n.empty() && defs.count(n) && !got.count(n)) {
                        got.insert(n);
                        loadAs(o, n, "%sp.r" + std::to_string(k) + "." + n.substr(1));
                    }
                }
            for (const auto& u : outside) loadAs(o, u, "%sp.o" + std::to_string(k) + "." + u.substr(1));
            const std::string pr = localCopy(o, false, "sp.ares" + std::to_string(k), looparr);
            o.push_back("  br label " + loopH);
            apred.push_back(pr);
        }
        o.push_back("");
        const auto hpreds = fn.Preds()[loopH];
        for (size_t bi = 0; bi < fn.blocks.size(); ++bi) {
            const llm::Block& b = fn.blocks[bi];
            if (R.count(b.label) && &b != S) continue;
            if (b.label == P || Bpart.count(b.label)) continue;
            o.push_back(b.index >= 0 ? header(b) : std::string("sp.a0:"));
            const bool inloop = hreg.count(b.label) != 0;
            std::vector<const llm::Instr*> instrs;
            for (size_t k = 0; k < b.instrs.size(); ++k)
                if (!(&b == S && k >= cut1)) instrs.push_back(&b.instrs[k]);
            if (b.label == loopH) {
                for (const auto* i : instrs) {
                    if (!i->isPhi) continue;
                    std::vector<std::pair<std::string, std::string>> ins;
                    for (const auto& in : i->phiIncoming) {
                        if (isResume(in.second)) {
                            const int kk = resumeIndex(in.second);
                            const std::string n = llm::OperandName(in.first);
                            ins.push_back({ !n.empty() && defs.count(n) ? "%sp.r" + std::to_string(kk) + "." + n.substr(1)
                                                                        : trim(in.first),
                                            "%" + apred[kk] });
                        } else {
                            ins.push_back({ hreg.count(in.second) ? ren(trim(in.first)) : trim(in.first), in.second });
                        }
                    }
                    std::string l = i->line.substr(0, i->line.find('['));
                    while (!l.empty() && l.back() == ' ') l.pop_back();
                    for (size_t k = 0; k < ins.size(); ++k)
                        l += (k ? ", [ " : " [ ") + ins[k].first + ", " + ins[k].second + " ]";
                    o.push_back(l);
                }
                // Each value from before the loop gets a phi of its own.
                for (const auto& u : outside) {
                    std::string l = "  %sp.h." + u.substr(1) + " = phi " + TypeOf(*defs[u]) + " ";
                    bool first = true;
                    for (const auto& pp : hpreds) {
                        if (isResume(pp)) continue;
                        l += (first ? "" : ", ") + std::string("[ ") + (hreg.count(pp) ? "%sp.h." + u.substr(1) : u) +
                             ", " + pp + " ]";
                        first = false;
                    }
                    for (size_t kk = 0; kk < resume.size(); ++kk) {
                        l += (first ? "" : ", ") + std::string("[ %sp.o") + std::to_string(kk) + "." + u.substr(1) +
                             ", %" + apred[kk] + " ]";
                        first = false;
                    }
                    o.push_back(l);
                }
                std::vector<const llm::Instr*> rest;
                for (const auto* i : instrs) if (!i->isPhi) rest.push_back(i);
                instrs = rest;
            }
            for (const auto* i : instrs) {
                if (skip.count(i)) continue;
                std::string line = retarget(i->line, b);
                if (trim(line) == "ret void") {
                    rawStore(o, "%sp.tb", "0");
                    line = "  br label %sp.ajoin";
                }
                aLine(o, inloop ? ren(line) : line);
            }
            if (&b == S) {
                std::vector<std::string> tail = { "  br label %sp.atail", "", "sp.atail:" };
                rawStore(tail, "%sp.tb", "1");
                for (const auto& u : store['A']) {
                    if (!dom[S->label].count(home[u])) continue;
                    auto ws = toWords(tail, u, TypeOf(*defs[u]));
                    for (size_t d = 0; d < ws.size(); ++d) rawStore(tail, addr(tail, field[u] + (unsigned)d), ws[d]);
                }
                std::vector<std::string> cl = carried;
                for (const auto& u : looparr) if (!has(cl, u)) cl.push_back(u);
                localCopy(tail, true, "sp.atail", cl);
                for (const char* l : { "  br label %sp.ajoin", "", "sp.ajoin:" }) tail.push_back(l);
                if (!saved.empty()) {
                    tail.push_back(barrier);
                    gsCopy(tail, true, "sp.ajoin");
                }
                tail.push_back("  ret void");
                for (const auto& l : tail) o.push_back(ren(l));
            }
            o.push_back("");
            std::vector<std::string> extra;
            if (isAround(b.label) && !leaveBlock(b, extra)) return false;
            for (size_t k = 0; k < past.size(); ++k)
                if (past[k].first == b.label) pastBlock(k, extra);
            for (const auto& l : extra) o.push_back(inloop ? ren(l) : l);
        }
        return true;
    };

    std::vector<std::string> A;
    if (!loopH.empty()) {
        if (!loopA(A)) return res;
    } else {
        if (draw) {
            // A draw's prologue branches (pass 0 counts), so it has an
            // entry of its own before the shader's.
            const llm::Block& entry = fn.blocks[0];
            A.push_back("sp.aentry:");
            prologue(A, 'A');
            rawStore(A, "%sp.tb", "0");
            A.push_back("  br label %" + (entry.index >= 0 ? entry.label.substr(1) : std::string("sp.a0")));
            A.push_back("");
        }
        for (size_t bi = 0; bi < fn.blocks.size(); ++bi) {
            const llm::Block& b = fn.blocks[bi];
            if (R.count(b.label) && &b != S) continue;
            if (b.label == P || Bpart.count(b.label)) continue;
            if (b.index >= 0) A.push_back(header(b));
            else if (bi == 0 && draw) A.push_back("sp.a0:");
            if (bi == 0 && !draw) {
                prologue(A, 'A');
                rawStore(A, "%sp.tb", "0");
            }
            if (&b == S) {
                for (size_t k = 0; k < b.instrs.size() && k < cut1; ++k) aLine(A, b.instrs[k].line);
                A.push_back("  br label %sp.atail");
                A.push_back("");
                A.push_back("sp.atail:");
                collect("sp.atail");
                put(A, 0, "1");
                for (const auto& u : store['A']) {
                    if (!dom[S->label].count(home[u])) continue;   // read only on a path past P (0.87.0)
                    auto ws = toWords(A, u, TypeOf(*defs[u]));
                    for (size_t d = 0; d < ws.size(); ++d) put(A, field[u] + (unsigned)d, ws[d]);
                }
                hcol = nullptr;
                localCopy(A, true, "sp.atail", carried);
                for (const char* l : { "  br label %sp.ajoin", "", "sp.ajoin:" }) A.push_back(l);
                if (helpers) A.push_back("@SPHELPERS@");
                if (!saved.empty()) {
                    A.push_back(barrier);
                    gsCopy(A, true, "sp.ajoin");
                }
                A.push_back("  ret void");
            } else {
                for (const auto& i : b.instrs) aLine(A, retarget(i.line, b));
            }
            A.push_back("");
            if (isAround(b.label) && !leaveBlock(b, A)) return res;
            for (size_t k = 0; k < past.size(); ++k)
                if (past[k].first == b.label) pastBlock(k, A);
        }

    }
    // Helper nodes (0.94.0), split.py's helper_nodes: at sp.ajoin, where
    // every path of A meets and the quad has come together again, the words
    // each path left as phis, this lane's node from them, then a node for
    // each of its quad neighbours, key and words read across the quad.
    if (helpers) {
        std::vector<std::string> preds;
        std::string cur;
        static const std::regex kLab(R"(^([\w.$-]+):)");
        static const std::regex kTo(R"(label %sp\.ajoin(?![\w.$-]))");
        std::smatch lm;
        for (const auto& l : A) {
            if (std::regex_search(l, lm, kLab)) { cur = lm[1].str(); continue; }
            if (!StartsWith(l, "  ")) continue;
            for (auto it = std::sregex_iterator(l.begin(), l.end(), kTo); it != std::sregex_iterator(); ++it)
                preds.push_back(cur);
        }
        std::set<unsigned> words = { 0 };
        for (const auto& hb : hblocks) for (const auto& w : hb.second) words.insert(w.first);
        std::vector<std::string> o;
        for (unsigned w : words) {
            std::string ins;
            for (const auto& p : preds) {
                std::string v = "0";
                auto hb = hblocks.find(p);
                if (hb != hblocks.end()) {
                    auto f = hb->second.find(w);
                    if (f != hb->second.end()) v = f->second;
                }
                ins += (ins.empty() ? "" : ", ") + std::string("[ ") + v + ", %" + p + " ]";
            }
            o.push_back("  %sp.hw" + std::to_string(w) + " = phi i32 " + ins);
        }
        for (unsigned w : words) put(o, w, "%sp.hw" + std::to_string(w));
        const std::string stride = std::to_string(4 * (K + pskey));
        // DXR_TIER11_SPLITPOISON=12, for the suite: no helper nodes written,
        // so a helper lane finds none, as before 0.94.0.
        const bool poison12 = pz && std::atoi(pz) == 12;
        for (int j = 1; j <= 3 && !poison12; ++j) {
            const std::string q = std::to_string(j - 1), h = "%sp.hn" + std::to_string(j);
            const std::string qo = "  ; QuadOp(value,op)";
            for (const std::string& l : {
                     "  " + h + "x = call float @dx.op.quadOp.f32(i32 123, float %sp.px, i8 " + q + ")" + qo,
                     "  " + h + "y = call float @dx.op.quadOp.f32(i32 123, float %sp.py, i8 " + q + ")" + qo,
                     "  " + h + "kx = fptoui float " + h + "x to i32", "  " + h + "ky = fptoui float " + h + "y to i32",
                     "  " + h + "1 = mul i32 " + h + "kx, 73856093", "  " + h + "2 = mul i32 " + h + "ky, 19349663",
                     "  " + h + "3 = xor i32 " + h + "1, " + h + "2",
                     "  " + h + "4 = xor i32 " + h + "3, " + (poison8 ? std::string("0") : std::string("%sp.kp")),
                     "  " + h + "7 = xor i32 " + h + "4, %sp.k6", "  " + h + "9 = xor i32 " + h + "7, %sp.k8",
                     "  " + h + "b = xor i32 " + h + "9, %sp.k10" })
                o.push_back(l);
            std::string hl = h + "b";
            if (tess) {
                o.push_back("  " + h + "w = xor i32 " + hl + ", %sp.kw5");
                hl = h + "w";
            }
            for (const std::string& l : {
                     "  " + h + "h = and i32 " + hl + ", %sp.mask", "  " + h + "5 = shl i32 " + h + "h, 2",
                     "  " + h + "o = add i32 " + h + "5, " + std::to_string(kHdr),
                     "  " + h + "m = add i32 %sp.n0, " + std::to_string(j),
                     "  " + h + "ok = icmp ult i32 " + h + "m, %sp.cap",
                     "  " + h + "n = select i1 " + h + "ok, i32 " + h + "m, i32 %sp.cap",
                     "  " + h + "s = mul i32 " + h + "n, " + stride, "  " + h + "d = add i32 %sp.nb, " + h + "s" })
                o.push_back(l);
            std::vector<std::string> keys = { h + "kx", h + "ky", "%sp.kp", "%sp.ks", "%sp.ki", "%sp.kd", "%sp.kq" };
            if (tess) for (int t = 0; t < 6; ++t) keys.push_back("%sp.kt" + std::to_string(t));
            for (size_t k = 0; k < keys.size(); ++k) {
                const std::string a = fresh("a");
                o.push_back("  " + a + " = add i32 " + h + "d, " + std::to_string(4 * k));
                rawStore(o, a, keys[k]);
            }
            o.push_back("  " + h + "l = select i1 " + h + "ok, i32 " + h + "o, i32 20");
            atomic(o, h + "p", 8, h + "l", h + "n");
            const std::string a = fresh("a");
            o.push_back("  " + a + " = add i32 " + h + "d, " + std::to_string(4 * keys.size()));
            rawStore(o, a, h + "p");
            o.push_back("  " + h + "t = add i32 " + h + "d, " + std::to_string(4 * pskey));
            for (unsigned w : words) {
                const std::string v = h + "w" + std::to_string(w);
                o.push_back("  " + v + " = call i32 @dx.op.quadOp.i32(i32 123, i32 %sp.hw" + std::to_string(w) +
                            ", i8 " + q + ")" + qo);
                const std::string a2 = fresh("a");
                o.push_back("  " + a2 + " = add i32 " + h + "t, " + std::to_string(4 * w));
                rawStore(o, a2, v);
            }
        }
        auto at = std::find(A.begin(), A.end(), std::string("@SPHELPERS@"));
        if (at != A.end()) {
            const size_t k = (size_t)(at - A.begin());
            A.erase(A.begin() + k);
            A.insert(A.begin() + k, o.begin(), o.end());
        }
    }

    // --- Q ---
    std::vector<std::string> Q = { "sp.qentry:" };
    for (const auto& u : carry['Q']) Q.push_back(defs[u]->line);
    prologue(Q, 'Q');
    rawLoad(Q, "%sp.tb", "%sp.al");
    for (const char* l : { "  %sp.alc = icmp eq i32 %sp.al, 1", "  br i1 %sp.alc, label %sp.qgo, label %sp.qret", "",
                           "sp.qret:", "  ret void", "", "sp.qgo:" })
        Q.push_back(l);
    loadAll(Q, 'Q');
    localCopy(Q, false, "sp.qgo", carry['Q']);
    rebuilt(Q, 'Q');
    const std::string sl = S->label.empty() ? "sp.s" : S->label.substr(1);
    Q.push_back("  br label %" + sl);
    Q.push_back("");
    Q.push_back(sl + ":");
    for (size_t k = cut1; k < S->instrs.size(); ++k) Q.push_back(S->instrs[k].line);
    Q.push_back("");
    for (const auto& b : fn.blocks)
        if (R.count(b.label) && &b != S) {
            Q.push_back(bare(header(b)));
            for (const auto& i : b.instrs) Q.push_back(i.line);
            Q.push_back("");
        }
    Q.push_back(bare(header(*Pb)));
    for (const auto& i : Pb->instrs) {
        if (!i.isPhi) continue;
        std::vector<std::pair<std::string, std::string>> keep;
        for (const auto& in : i.phiIncoming) if (R.count(in.second)) keep.push_back(in);
        if (keep.size() == i.phiIncoming.size()) { Q.push_back(i.line); continue; }
        // The incomings around the query are part A's.
        std::string l = i.line.substr(0, i.line.find('['));
        while (!l.empty() && l.back() == ' ') l.pop_back();
        for (size_t k = 0; k < keep.size(); ++k) {
            std::string v = keep[k].first;
            while (!v.empty() && v.back() == ' ') v.pop_back();
            while (!v.empty() && v.front() == ' ') v.erase(v.begin());
            l += (k ? ", [ " : " [ ") + v + ", " + keep[k].second + " ]";
        }
        Q.push_back(l);
    }
    for (const auto& u : store['Q']) {
        auto ws = toWords(Q, u, TypeOf(*defs[u]));
        for (size_t d = 0; d < ws.size(); ++d) rawStore(Q, addr(Q, field[u] + (unsigned)d), ws[d]);
    }
    localCopy(Q, true, P.substr(1), qout);
    Q.push_back("  ret void");
    Q.push_back("");

    // --- B ---
    std::vector<std::string> Bt = { "sp.bentry:" };
    for (const auto& u : carry['B']) Bt.push_back(defs[u]->line);
    prologue(Bt, 'B');
    std::string pred = "sp.bentry";
    if (!saved.empty()) {
        pred = gsCopy(Bt, false, pred);
        Bt.push_back(barrier);
    }
    rawLoad(Bt, "%sp.tb", "%sp.al");
    for (const char* l : { "  %sp.alc = icmp ne i32 %sp.al, 0", "  br i1 %sp.alc, label %sp.bgo, label %sp.bret", "",
                           "sp.bret:" })
        Bt.push_back(l);
    // A pixel shader's invocation with no node, or one that did not reach the
    // query: discarded in A, so discarded here, its values zeros (a helper
    // lane goes on with them, for its neighbours' derivatives).
    if (ps && loopH.empty()) {
        Bt.push_back("  call void @dx.op.discard(i32 82, i1 true)  ; Discard(condition)");
        Bt.push_back("  br label %sp.bgo");
    } else {
        Bt.push_back(loopH.empty() ? "  ret void" : "  br label %sp.bjoin");
    }
    Bt.push_back("");
    Bt.push_back("sp.bgo:");
    loadAll(Bt, 'B');
    localCopy(Bt, false, "sp.bgo", carry['B']);
    rebuilt(Bt, 'B');
    // What A output (0.96.0), first thing: B's own writes come after, as in
    // the shader. DXR_TIER11_SPLITPOISON=13, for the suite: not written.
    if (aOut && loopH.empty() && !(pz && std::atoi(pz) == 13))
        for (const auto& c : outs) {
            const std::string w = fresh("w");
            rawLoad(Bt, addr(Bt, outw[std::make_tuple(c.sid, c.row, c.col)]), w);
            const std::string v = fresh("v");
            fromWords(Bt, v, c.ty, { w });
            Bt.push_back("  call void @dx.op.storeOutput." + c.ov + "(i32 5, i32 " + std::to_string(c.sid) + ", i32 " +
                         std::to_string(c.row) + ", i8 " + std::to_string(c.col) + ", " + c.ty + " " + v +
                         ")  ; StoreOutput(outputSigId,rowIndex,colIndex,value)");
        }
    if (!past.empty()) {
        std::string sw = "  switch i32 %sp.al, label %" + P.substr(1) + " [ ";
        for (size_t k = 0; k < past.size(); ++k)
            sw += (k ? " " : "") + std::string("i32 ") + std::to_string(3 + k) + ", label %sp.bgx" + std::to_string(k);
        Bt.push_back(sw + " ]");
        for (size_t k = 0; k < past.size(); ++k) {
            Bt.push_back("");
            Bt.push_back("sp.bgx" + std::to_string(k) + ":");
            Bt.push_back("  br label " + past[k].second);
        }
        Bt.push_back("");
    } else {
        Bt.push_back("  br label %" + P.substr(1));
        Bt.push_back("");
    }
    // In a loop (0.88.0) B ends every way at sp.bjoin, which takes the
    // barrier before groupshared memory is copied out: a return leaves the
    // thread done, an edge back to H goes through its resume block.
    auto bline = [&](std::string l, const std::string& label) {
        if (loopH.empty()) { Bt.push_back(l); return; }
        if (isResume(label)) l = relabel(l, loopH, "%sp.bres" + std::to_string(resumeIndex(label)));
        if (mlog(Bt, l)) return;
        if (draw) {
            // A pixel shader (0.95.0): its outputs and its discard wait in the
            // node for part F; finishing says so.
            static const std::regex kDisc(R"RX(@dx\.op\.discard\(i32 82, i1 ([^)]+)\))RX");
            std::smatch m;
            if (std::regex_search(l, m, kStoreOut)) {
                const auto ws = toWords(Bt, trim(m[6].str()), m[5].str());
                const auto key = std::make_tuple(std::stoi(m[2].str()), std::stoi(m[3].str()), std::stoi(m[4].str()));
                rawStore(Bt, addr(Bt, outw[key]), ws[0]);
                return;
            }
            if (std::regex_search(l, m, kDisc)) {
                const std::string w = fresh("w");
                Bt.push_back("  " + w + " = zext i1 " + trim(m[1].str()) + " to i32");
                const std::string d = fresh("d");
                atomic(Bt, d, 2, addr(Bt, wDisc), w);
                return;
            }
        }
        if (trim(l) == "ret void") {
            if (draw) rawStore(Bt, addr(Bt, wDone), "1");
            rawStore(Bt, "%sp.tb", "0");
            l = "  br label %sp.bjoin";
        }
        Bt.push_back(l);
    };
    Bt.push_back(header(*Pb));
    for (const auto& i : Pb->instrs) if (!i.isPhi) bline(i.line, P);
    Bt.push_back("");
    for (const auto& b : fn.blocks)
        if (Bpart.count(b.label) && b.label != P) {
            Bt.push_back(header(b));
            for (const auto& i : b.instrs) {
                std::string l = i.line;
                // T's phis: the A block's edge comes from sp.bgxK now.
                for (size_t k = 0; k < past.size(); ++k) {
                    if (past[k].second != b.label) continue;
                    size_t f = l.find_first_not_of(' ');
                    if (f == std::string::npos || l[f] != '%' || l.find(" = phi ") == std::string::npos) continue;
                    std::string x = past[k].first;
                    std::string esc;
                    for (char c : x) { if (std::strchr(".$\\^*+?()[]{}|", c)) esc += '\\'; esc += c; }
                    const std::regex pat("(,\\s*)" + esc + "(\\s*\\])");
                    l = std::regex_replace(l, pat, "$1%sp.bgx" + std::to_string(k) + "$2");
                }
                bline(l, b.label);
            }
            Bt.push_back("");
        }
    if (!loopH.empty()) {
        for (size_t k = 0; k < resume.size(); ++k) {
            // The edge k back to H: the resume code, H's phi values for this
            // edge, the loop's local arrays, and another round wanted.
            Bt.push_back("sp.bres" + std::to_string(k) + ":");
            rawStore(Bt, "%sp.tb", std::to_string(rc0 + k));
            std::set<std::string> got;
            for (const auto* i : hphis)
                for (const auto& in : i->phiIncoming) {
                    const std::string n = llm::OperandName(in.first);
                    if (in.second == resume[k] && !n.empty() && defs.count(n) && !got.count(n)) {
                        got.insert(n);
                        auto ws = toWords(Bt, n, TypeOf(*defs[n]));
                        for (size_t d = 0; d < ws.size(); ++d) rawStore(Bt, addr(Bt, field[n] + (unsigned)d), ws[d]);
                    }
                }
            std::vector<std::string> bl;
            for (const auto& u : carry['B']) if (has(looparr, u)) bl.push_back(u);
            localCopy(Bt, true, "sp.bres" + std::to_string(k), bl);
            rawStore(Bt, "16", "1");
            Bt.push_back("  br label %sp.bjoin");
            Bt.push_back("");
        }
        Bt.push_back("sp.bjoin:");
        if (!saved.empty()) {
            Bt.push_back(barrier);
            gsCopy(Bt, true, "sp.bjoin");
        }
        Bt.push_back("  ret void");
        Bt.push_back("");
    }

    res.K = K;
    res.G = G;
    for (int c = 0; c < 3; ++c) res.threads[c] = nt[c];
    res.stored = (unsigned)(store['A'].size() + store['Q'].size());
    for (const auto& x : saved) res.saved.push_back(x.g);
    res.loops = !loopH.empty();
    // Part F (0.95.0), split.py's: the draw as the application made it, each
    // invocation writing what B left in its node, or discarding.
    std::vector<std::string> F;
    if (draw && !loopH.empty()) {
        F.push_back("sp.bentry:");
        prologue(F, 'B');
        rawLoad(F, addr(F, wDone), "%sp.fd");
        rawLoad(F, addr(F, wDisc), "%sp.fx");
        push(F, { "  %sp.fd1 = icmp ne i32 %sp.fd, 0", "  %sp.fx1 = icmp eq i32 %sp.fx, 0",
                  "  %sp.fok = and i1 %sp.fd1, %sp.fx1", "  br i1 %sp.fok, label %sp.fout, label %sp.fdis", "",
                  "sp.fdis:" });
        if (ps) F.push_back("  call void @dx.op.discard(i32 82, i1 true)  ; Discard(condition)");
        push(F, { "  ret void", "", "sp.fout:" });
        for (const auto& c : outs) {
            const std::string w = fresh("w");
            rawLoad(F, addr(F, outw[std::make_tuple(c.sid, c.row, c.col)]), w);
            const std::string v = fresh("v");
            fromWords(F, v, c.ty, { w });
            F.push_back("  call void @dx.op.storeOutput." + c.ov + "(i32 5, i32 " + std::to_string(c.sid) + ", i32 " +
                        std::to_string(c.row) + ", i8 " + std::to_string(c.col) + ", " + c.ty + " " + v +
                        ")  ; StoreOutput(outputSigId,rowIndex,colIndex,value)");
        }
        F.push_back("  ret void");
        F.push_back("");
    }
    // Part F of a mesh shader's query in a loop (0.106.0), split.py's: each
    // block's logged ops where its word is set, in the shader's order;
    // SetMeshOutputCounts first, by every thread, with the counts a thread
    // that logged it leaves in groupshared memory (0 and 0 when none did).
    int n0 = -1;
    if (meshOps) {
        F.push_back("sp.bentry:");
        prologue(F, 'B');
        for (size_t n = 0; n < msites.size(); ++n)
            if (msites[n].head.find("@dx.op.setMeshOutputCounts(") != std::string::npos) { n0 = (int)n; break; }
        std::vector<int> nd;
        for (size_t n = 0; n < msites.size(); ++n)
            if (msites[n].head.find("@dx.op.dispatchMesh.") != std::string::npos) nd.push_back((int)n);
        auto operand = [&](const MArg& a) {
            if (a.f < 0) return a.v;
            std::vector<std::string> ws;
            for (int d = 0; d < Dwords(a.ty); ++d) {
                const std::string w = fresh("l");
                rawLoad(F, addr(F, (unsigned)a.f + (unsigned)d), w);
                ws.push_back(w);
            }
            const std::string u = fresh("m");
            fromWords(F, u, a.ty, ws);
            return u;
        };
        if (!nd.empty()) {
            // An amplification shader's (0.110.0): the payload copied back in,
            // then DispatchMesh by every thread, its own logged operands.
            if (nd.size() > 1 || msites.size() > 1) {
                res.error = "an amplification shader with its query in a loop and more than one DispatchMesh";
                return res;
            }
            if (!saved.empty()) {
                gsCopy(F, false, "sp.bentry");
                F.push_back(barrier);
            }
            std::string l = msites[nd[0]].head;
            for (size_t k = 0; k < msites[nd[0]].args.size(); ++k) {
                const MArg& a = msites[nd[0]].args[k];
                const std::string v = operand(a);
                l += (k ? ", " : "") + a.ty + " " + v;
            }
            F.push_back(l + msites[nd[0]].tail);
            mgroups.clear();
        }
        if (n0 >= 0) {
            size_t g0 = 0;
            for (size_t g = 0; g < mgroups.size(); ++g)
                if (std::find(mgroups[g].sites.begin(), mgroups[g].sites.end(), n0) != mgroups[g].sites.end()) {
                    g0 = g;
                    break;
                }
            push(F, { "  %sp.mp0 = getelementptr [2 x i32], [2 x i32] addrspace(3)* @sp.mcount, i32 0, i32 0",
                      "  %sp.mp1 = getelementptr [2 x i32], [2 x i32] addrspace(3)* @sp.mcount, i32 0, i32 1",
                      "  %sp.mz = icmp eq i32 %sp.fi, 0", "  br i1 %sp.mz, label %sp.mzs, label %sp.mzb", "", "sp.mzs:",
                      "  store i32 0, i32 addrspace(3)* %sp.mp0, align 4",
                      "  store i32 0, i32 addrspace(3)* %sp.mp1, align 4", "  br label %sp.mzb", "", "sp.mzb:" });
            F.push_back(barrier);
            rawLoad(F, addr(F, mgroups[g0].flag), "%sp.mzf");
            push(F, { "  %sp.mzc = icmp ne i32 %sp.mzf, 0", "  br i1 %sp.mzc, label %sp.mzw, label %sp.mzr", "",
                      "sp.mzw:" });
            for (int k = 1; k <= 2; ++k) {
                const std::string v = operand(msites[n0].args[k]);
                F.push_back("  store i32 " + v + ", i32 addrspace(3)* %sp.mp" + std::to_string(k - 1) + ", align 4");
            }
            push(F, { "  br label %sp.mzr", "", "sp.mzr:" });
            F.push_back(barrier);
            push(F, { "  %sp.mn0 = load i32, i32 addrspace(3)* %sp.mp0, align 4",
                      "  %sp.mn1 = load i32, i32 addrspace(3)* %sp.mp1, align 4" });
            F.push_back(msites[n0].head + "i32 168, i32 %sp.mn0, i32 %sp.mn1" + msites[n0].tail);
        }
        for (size_t g = 0; g < mgroups.size(); ++g) {
            std::vector<int> sites;
            for (int n : mgroups[g].sites) if (n != n0) sites.push_back(n);
            if (sites.empty()) continue;
            const std::string gk = std::to_string(g);
            rawLoad(F, addr(F, mgroups[g].flag), "%sp.mw" + gk);
            push(F, { "  %sp.mc" + gk + " = icmp ne i32 %sp.mw" + gk + ", 0",
                      "  br i1 %sp.mc" + gk + ", label %sp.mr" + gk + ", label %sp.mj" + gk, "", "sp.mr" + gk + ":" });
            for (int n : sites) {
                std::string l = msites[n].head;
                for (size_t k = 0; k < msites[n].args.size(); ++k) {
                    const MArg& a = msites[n].args[k];
                    const std::string v = operand(a);
                    l += (k ? ", " : "") + a.ty + " " + v;
                }
                F.push_back(l + msites[n].tail);
            }
            push(F, { "  br label %sp.mj" + gk, "", "sp.mj" + gk + ":" });
        }
        push(F, { "  ret void", "" });
    }
    if (!MakeModule(text, fn, A, sm66, &res.a, &res.error) || !MakeModule(text, fn, Q, sm66, &res.q, &res.error) ||
        !MakeModule(text, fn, Bt, sm66, &res.b, &res.error))
        return res;
    if (!F.empty() && !MakeModule(text, fn, F, sm66, &res.f, &res.error)) return res;
    if (n0 >= 0) {
        // Before the line the function starts on (split.py inserts it there).
        const size_t at = res.f.rfind("define ", 0) == 0 ? 0 : res.f.find("\ndefine ") + 1;
        res.f.insert(at, "@sp.mcount = addrspace(3) global [2 x i32] undef, align 4\n");
    }
    if (draw) {
        res.pixel = true;
        res.vertex = vs;
        res.nodeKey = pskey;
        res.a = PsEntry(res.a, false, false);
        res.q = PsEntry(res.q, true, true);
        // B writes no output in a loop: it goes without them, as A does.
        if (!loopH.empty()) res.b = PsEntry(res.b, false, false);
    }
    res.ok = true;
    return res;
}

#include "asfed.inc"

}  // namespace rq
