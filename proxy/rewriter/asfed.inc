// split.py's asfed.py (0.113.0, plan step 6 d): a RayQuery mesh shader behind
// an amplification shader, the payload crossing into its split. Included by
// split.cpp inside namespace rq, so it reaches the split's own helpers. The
// layout of the scratch buffer and the capture is in asfed.py's docstring.
// Held byte-identical to the Python.

namespace {

const char* const kPayT = "%struct.sp_pay";

// A parsed type: 's' a struct (f its fields), 'a' an array (n of f[0]), 'n' a
// named type (name), 'x' a scalar (name).
struct PTy {
    char kind = 'x';
    std::string name;
    int n = 0;
    std::vector<PTy> f;
};

PTy ParseTy(const std::string& s, size_t& i) {
    while (i < s.size() && s[i] == ' ') ++i;
    PTy t;
    if (i < s.size() && s[i] == '{') {
        ++i;
        t.kind = 's';
        while (true) {
            while (i < s.size() && s[i] == ' ') ++i;
            if (i >= s.size() || s[i] == '}') { ++i; return t; }
            t.f.push_back(ParseTy(s, i));
            while (i < s.size() && s[i] == ' ') ++i;
            if (i < s.size() && s[i] == ',') ++i;
        }
    }
    if (i < s.size() && s[i] == '[') {
        static const std::regex kArr(R"(^\[(\d+) x )");
        std::smatch m;
        const std::string rest = s.substr(i);
        std::regex_search(rest, m, kArr);
        t.kind = 'a';
        t.n = std::stoi(m[1].str());
        size_t j = i + m[0].length();
        t.f.push_back(ParseTy(s, j));
        while (j < s.size() && s[j] == ' ') ++j;
        i = j + 1;
        return t;
    }
    static const std::regex kWord(R"RX(^(%[\w.$-]+|[\w]+))RX");
    std::smatch m;
    const std::string rest = s.substr(i);
    std::regex_search(rest, m, kWord);
    t.name = m[1].str();
    t.kind = t.name[0] == '%' ? 'n' : 'x';
    i += m[0].length();
    return t;
}

PTy ParseTyStr(const std::string& s) {
    size_t i = 0;
    return ParseTy(s, i);
}

bool ScalarSize(const std::string& t, unsigned* sz, unsigned* al) {
    if (t == "i32" || t == "float") { *sz = 4; *al = 4; return true; }
    if (t == "i64" || t == "double") { *sz = 8; *al = 8; return true; }
    return false;
}

struct PayLeaf {
    std::vector<int> path;
    std::string scalar;
    unsigned off = 0;
};

struct PayLayout {
    std::map<std::string, std::string> types;
    std::vector<PayLeaf> leaves;
    unsigned size = 0, align = 1;
    std::string error;

    bool Size(const PTy& t, unsigned* sz, unsigned* al) {
        if (t.kind == 'x') {
            if (!ScalarSize(t.name, sz, al)) {
                error = "a payload holding a " + t.name + " (a payload of 32- and 64-bit scalars only)";
                return false;
            }
            return true;
        }
        if (t.kind == 'n') {
            auto it = types.find(t.name);
            if (it == types.end()) {
                error = "a payload of a type the module does not define: " + t.name;
                return false;
            }
            return Size(ParseTyStr(it->second), sz, al);
        }
        if (t.kind == 'a') {
            unsigned esz = 0, eal = 1;
            if (!Size(t.f[0], &esz, &eal)) return false;
            *sz = esz * (unsigned)t.n;
            *al = eal;
            return true;
        }
        unsigned size2 = 0, align2 = 1;
        for (const auto& f : t.f) {
            unsigned fsz = 0, fal = 1;
            if (!Size(f, &fsz, &fal)) return false;
            if (size2 % fal) size2 += fal - size2 % fal;
            size2 += fsz;
            align2 = (std::max)(align2, fal);
        }
        if (size2 % align2) size2 += align2 - size2 % align2;
        *sz = size2;
        *al = align2;
        return true;
    }

    bool Walk(const PTy& t, const std::vector<int>& path, unsigned off, unsigned* sz, unsigned* al) {
        if (t.kind == 'x') {
            if (!ScalarSize(t.name, sz, al)) {
                error = "a payload holding a " + t.name + " (a payload of 32- and 64-bit scalars only)";
                return false;
            }
            leaves.push_back({ path, t.name, off });
            return true;
        }
        if (t.kind == 'n') {
            auto it = types.find(t.name);
            if (it == types.end()) {
                error = "a payload of a type the module does not define: " + t.name;
                return false;
            }
            return Walk(ParseTyStr(it->second), path, off, sz, al);
        }
        if (t.kind == 'a') {
            unsigned esz = 0, eal = 1;
            if (!Size(t.f[0], &esz, &eal)) return false;
            for (int k = 0; k < t.n; ++k) {
                std::vector<int> p = path;
                p.push_back(k);
                unsigned s1 = 0, a1 = 1;
                if (!Walk(t.f[0], p, off + (unsigned)k * esz, &s1, &a1)) return false;
            }
            *sz = esz * (unsigned)t.n;
            *al = eal;
            return true;
        }
        unsigned size2 = 0, align2 = 1;
        for (size_t k = 0; k < t.f.size(); ++k) {
            unsigned fsz = 0, fal = 1;
            if (!Size(t.f[k], &fsz, &fal)) return false;
            if (size2 % fal) size2 += fal - size2 % fal;
            std::vector<int> p = path;
            p.push_back((int)k);
            unsigned s1 = 0, a1 = 1;
            if (!Walk(t.f[k], p, off + size2, &s1, &a1)) return false;
            size2 += fsz;
            align2 = (std::max)(align2, fal);
        }
        if (size2 % align2) size2 += align2 - size2 % align2;
        *sz = size2;
        *al = align2;
        return true;
    }

    bool Init(const std::string& text, const std::string& name) {
        static const std::regex kType(R"RX(^(%[\w.$"<>-]+) = type (.*)$)RX");
        std::smatch m;
        for (const auto& l : llm::SplitLines(text))
            if (std::regex_match(l, m, kType)) types[m[1].str()] = m[2].str();
        if (!types.count(name)) {
            error = "a payload of a type the module does not define: " + name;
            return false;
        }
        PTy t;
        t.kind = 'n';
        t.name = name;
        if (!Walk(t, {}, 0, &size, &align)) return false;
        if (size % 4) size += 4 - size % 4;
        if (size + 16 > 16384) {
            error = "a payload of " + std::to_string(size) +
                    " bytes, past the 16384 a payload may have with the shim's key after it";
            return false;
        }
        return true;
    }
};

std::string ReEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (!(std::isalnum((unsigned char)c) || c == '_' || c == '%')) o += '\\';
        o += c;
    }
    return o;
}

bool Sm66Any(const std::string& text) {
    static const std::regex kSm(R"RX(^!\d+ = !\{!"\w+", i32 (\d+), i32 (\d+)\})RX");
    for (const auto& l : llm::SplitLines(text)) {
        std::smatch m;
        if (std::regex_search(l, m, kSm)) {
            const int a = std::stoi(m[1].str()), b = std::stoi(m[2].str());
            return a > 6 || (a == 6 && b >= 6);
        }
    }
    return false;
}

std::vector<std::string> AfHandle(bool sm66) {
    const std::string H = kHandle;
    if (sm66)
        return { "  %sp.hb = call " + H + " @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind { i32 0, i32 0, "
                 "i32 " + std::to_string(kSpace) + ", i8 1 }, i32 0, i1 false)  ; CreateHandleFromBinding(bind,index,"
                 "nonUniformIndex)",
                 "  %sp.h = call " + H + " @dx.op.annotateHandle(i32 216, " + H + " %sp.hb, "
                 "%dx.types.ResourceProperties { i32 4107, i32 0 })  ; AnnotateHandle(res,props)  resource: "
                 "RWByteAddressBuffer" };
    return { "  %sp.h = call " + H + " @dx.op.createHandle(i32 57, i8 1, i32 @UAVID@, i32 0, i1 false)  "
             "; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)" };
}

void AfLoad(std::vector<std::string>& o, const std::string& at, const std::string& name) {
    o.push_back("  " + name + ".r = call " + std::string(kResRet) + " @dx.op.rawBufferLoad.i32(i32 139, " +
                std::string(kHandle) + " %sp.h, i32 " + at + ", i32 undef, i8 1, i32 4)  "
                "; RawBufferLoad(srv,index,elementOffset,mask,alignment)");
    o.push_back("  " + name + " = extractvalue " + std::string(kResRet) + " " + name + ".r, 0");
}

void AfStore(std::vector<std::string>& o, const std::string& at, const std::string& v) {
    o.push_back("  call void @dx.op.rawBufferStore.i32(i32 140, " + std::string(kHandle) + " %sp.h, i32 " + at +
                ", i32 undef, i32 " + v + ", i32 undef, i32 undef, i32 undef, i8 1, i32 4)  ; RawBufferStore(uav,"
                "index,elementOffset,value0,value1,value2,value3,mask,alignment)");
}

void AfTables(std::vector<std::string>& o, unsigned K, unsigned NT, unsigned G) {
    AfLoad(o, "20", "%sp.nn");
    o.push_back("  %sp.t0 = mul i32 %sp.nn, " + std::to_string(4 * (K * NT + G)));
    o.push_back("  %sp.tt = add i32 %sp.t0, " + std::to_string(kHdr));
    o.push_back("  %sp.t2 = mul i32 %sp.nn, 16");
    o.push_back("  %sp.pt = add i32 %sp.tt, %sp.t2");
}

std::string AfN(const std::string& name, const char* what, int k) {
    return "%sp." + name + what + std::to_string(k);
}

std::string AfLeafWords(std::vector<std::string>& o, const std::string& at, const std::string& name, int k,
                        const std::string& scalar, const std::string& res = std::string()) {
    if (scalar == "i32") {
        const std::string r = res.empty() ? AfN(name, "w", k) : res;
        AfLoad(o, at, r);
        return r;
    }
    if (scalar == "float") {
        AfLoad(o, at, AfN(name, "w", k));
        const std::string r = res.empty() ? AfN(name, "v", k) : res;
        o.push_back("  " + r + " = bitcast i32 " + AfN(name, "w", k) + " to float");
        return r;
    }
    o.push_back("  " + AfN(name, "a", k) + " = add i32 " + at + ", 4");
    AfLoad(o, at, AfN(name, "l", k));
    AfLoad(o, AfN(name, "a", k), AfN(name, "h", k));
    o.push_back("  " + AfN(name, "x", k) + " = zext i32 " + AfN(name, "l", k) + " to i64");
    o.push_back("  " + AfN(name, "y", k) + " = zext i32 " + AfN(name, "h", k) + " to i64");
    o.push_back("  " + AfN(name, "z", k) + " = shl i64 " + AfN(name, "y", k) + ", 32");
    o.push_back("  " + AfN(name, "q", k) + " = or i64 " + AfN(name, "x", k) + ", " + AfN(name, "z", k));
    const std::string r = !res.empty() ? res : scalar == "double" ? AfN(name, "v", k) : AfN(name, "q", k);
    if (scalar == "double")
        o.push_back("  " + r + " = bitcast i64 " + AfN(name, "q", k) + " to double");
    else if (!res.empty())
        o.push_back("  " + r + " = add i64 " + AfN(name, "q", k) + ", 0");
    return r;
}

void AfWordStores(std::vector<std::string>& o, const std::string& at, const std::string& name, int k,
                  const std::string& scalar, const std::string& v) {
    if (scalar == "i32") {
        AfStore(o, at, v);
        return;
    }
    if (scalar == "float") {
        o.push_back("  " + AfN(name, "b", k) + " = bitcast float " + v + " to i32");
        AfStore(o, at, AfN(name, "b", k));
        return;
    }
    std::string q = v;
    if (scalar == "double") {
        o.push_back("  " + AfN(name, "b", k) + " = bitcast double " + v + " to i64");
        q = AfN(name, "b", k);
    }
    o.push_back("  " + AfN(name, "l", k) + " = trunc i64 " + q + " to i32");
    o.push_back("  " + AfN(name, "u", k) + " = lshr i64 " + q + ", 32");
    o.push_back("  " + AfN(name, "h", k) + " = trunc i64 " + AfN(name, "u", k) + " to i32");
    o.push_back("  " + AfN(name, "a", k) + " = add i32 " + at + ", 4");
    AfStore(o, at, AfN(name, "l", k));
    AfStore(o, AfN(name, "a", k), AfN(name, "h", k));
}

std::string AfPath(const std::vector<int>& p) {
    std::string o;
    for (size_t i = 0; i < p.size(); ++i) o += (i ? ", i32 " : "i32 ") + std::to_string(p[i]);
    return o;
}

// The node of the entry's state of `tag` (9 mesh, 10 amplification) and its fields.
bool AfState(const std::string& text, int tag, int* nid, std::vector<std::string>* f) {
    auto md = Md(text);
    const int ep = EntryId(text);
    if (ep < 0 || !md.count(ep)) return false;
    const auto entry = llm::SplitArgs(md[ep]);
    if (entry.size() < 5 || entry[4].size() < 2) return false;
    const auto props = llm::SplitArgs(md[std::stoi(entry[4].substr(1))]);
    for (size_t k = 0; k + 1 < props.size(); k += 2)
        if (props[k] == "i32 " + std::to_string(tag)) {
            *nid = std::stoi(props[k + 1].substr(1));
            *f = llm::SplitArgs(md[*nid]);
            return true;
        }
    return false;
}

bool AfIsType(const std::string& l) {
    static const std::regex kT(R"RX(^%[\w.$"<>-]+ = type )RX");
    return std::regex_search(l, kT);
}

std::string AfWithResources(const std::string& text0) {
    std::string text = text0;
    static const std::regex kH(R"(^%dx\.types\.Handle = type )");
    bool have = false;
    for (const auto& l : llm::SplitLines(text))
        if (std::regex_search(l, kH)) have = true;
    if (!have) {
        auto lines = llm::SplitLines(text);
        int last = -1;
        for (size_t k = 0; k < lines.size(); ++k)
            if (AfIsType(lines[k])) last = (int)k;
        lines.insert(lines.begin() + last + 1, "%dx.types.Handle = type { i8* }");
        text = Join(lines);
    }
    for (const auto& l : llm::SplitLines(text))
        if (StartsWith(l, "!dx.resources = ")) return text;
    auto md = Md(text);
    const int ep = EntryId(text);
    const int nid = md.rbegin()->first + 1;
    auto entry = llm::SplitArgs(md[ep]);
    entry[3] = "!" + std::to_string(nid);
    text = SetNode(text, ep, JoinComma(entry));
    auto lines = llm::SplitLines(text);
    for (size_t k = 0; k < lines.size(); ++k)
        if (StartsWith(lines[k], "!dx.entryPoints = ")) {
            lines.insert(lines.begin() + k, "!dx.resources = !{!" + std::to_string(nid) + "}");
            break;
        }
    return RStripNl(Join(lines)) + "\n!" + std::to_string(nid) + " = !{null, null, null, null}\n";
}

}  // namespace

// A payload a mesh shader declares and never reads (0.116.0): only its size
// in the mesh state, which D3D12 holds to the amplification shader's. It
// stands as this many dwords.
const char* const kUnreadPay = "%struct.sp_mpay";

unsigned AsFedDeclaredPayload(const std::string& text) {
    int nid = -1;
    std::vector<std::string> f;
    if (!AfState(text, 9, &nid, &f) || f.size() < 5) return 0;
    return (unsigned)std::stoul(Field2(f[4]));
}

bool AsFedWithUnread(const std::string& text, unsigned pb, std::string* out, std::string* why) {
    if (pb % 4) {
        *why = "a mesh shader declaring a payload of " + std::to_string(pb) + " bytes it never reads, not whole dwords";
        return false;
    }
    auto lines = llm::SplitLines(text);
    int last = -1;
    for (size_t k = 0; k < lines.size(); ++k)
        if (AfIsType(lines[k])) last = (int)k;
    lines.insert(lines.begin() + last + 1, std::string(kUnreadPay) + " = type { [" + std::to_string(pb / 4) + " x i32] }");
    *out = Join(lines);
    return true;
}

bool AsFedMeshPayload(const std::string& text, std::string* type) {
    static const std::regex k(R"RX(= call (%[\w.$-]+)\* @dx\.op\.getMeshPayload\.[\w.$-]+\(i32 170\))RX");
    std::smatch m;
    if (!std::regex_search(text, m, k)) return false;
    *type = m[1].str();
    return true;
}

bool AsFedCompute(const std::string& text, const std::string& ptype, unsigned K, unsigned NT, unsigned G,
                  bool guard, std::string* out, std::string* why) {
    PayLayout lay;
    if (!lay.Init(text, ptype)) { *why = lay.error; return false; }
    auto lines = llm::SplitLines(text);
    size_t d = 0;
    while (d < lines.size() && !StartsWith(lines[d], "define void @")) ++d;
    size_t end = d;
    while (end < lines.size() && lines[end] != "}") ++end;
    std::vector<std::string> body(lines.begin() + d + 1, lines.begin() + end);
    int pe = -1, gz = -1;
    for (size_t k = 0; k < body.size(); ++k) {
        if (StartsWith(body[k], "  %sp.tb = ") || StartsWith(body[k], "  %sp.gb = ")) pe = (int)k;
        if (gz < 0 && StartsWith(body[k], "  %sp.gz = ")) gz = (int)k;
    }
    if (pe < 0 || gz < 0) { *why = "a part with no prologue where the split puts it"; return false; }
    std::vector<std::string> o;
    AfTables(o, K, NT, G);
    std::vector<std::string> pre(body.begin(), body.begin() + gz + 1);
    pre.insert(pre.end(), o.begin(), o.end());
    pre.insert(pre.end(), body.begin() + gz + 1, body.begin() + pe + 1);
    for (auto& l : pre)
        if (StartsWith(l, "  %sp.n2 = ")) l = "  %sp.n2 = add i32 %sp.nn, 0";
    std::vector<std::string> rest(body.begin() + pe + 1, body.end());
    std::vector<std::string> t = { "  %sp.t1 = mul i32 %sp.gl, 16", "  %sp.ta = add i32 %sp.tt, %sp.t1" };
    AfLoad(t, "%sp.ta", "%sp.pa");
    for (int c = 0; c < 3; ++c) {
        t.push_back("  %sp.tg" + std::to_string(c) + " = add i32 %sp.ta, " + std::to_string(4 * (c + 1)));
        AfLoad(t, "%sp.tg" + std::to_string(c), "%sp.pg" + std::to_string(c));
    }
    t.push_back("  %sp.t3 = mul i32 %sp.pa, " + std::to_string(16 + lay.size));
    t.push_back("  %sp.t4 = add i32 %sp.pt, %sp.t3");
    t.push_back("  %sp.pb = add i32 %sp.t4, 32");
    static const std::regex kGid(R"RX(^  (%[\w.$-]+) = call i32 @dx\.op\.groupId\.i32\(i32 94, i32 ([012])\))RX");
    const std::regex kPay("^  (%[\\w.$-]+) = call " + ReEscape(ptype) +
                          "\\* @dx\\.op\\.getMeshPayload\\.[\\w.$-]+\\(i32 170\\)");
    static const std::regex kGep(
        R"RX(^  (%[\w.$-]+) = getelementptr (?:inbounds )?(.+?), (.+?)\* (%[\w.$-]+)((?:, i32 [^,]+)*)\s*$)RX");
    static const std::regex kLd(R"RX(^  (%[\w.$-]+) = load (i32|float|i64|double), \2\* (%[\w.$-]+)(?:, align \d+)?)RX");
    std::map<std::string, PTy> off;
    std::vector<std::string> outl;
    int k = 0;
    for (const auto& l : rest) {
        std::smatch m;
        if (std::regex_search(l, m, kGid) && !StartsWith(m[1].str(), "%sp.")) {
            outl.push_back("  " + m[1].str() + " = add i32 %sp.pg" + m[2].str() + ", 0");
            continue;
        }
        if (std::regex_search(l, m, kPay)) {
            PTy n;
            n.kind = 'n';
            n.name = ptype;
            off[m[1].str()] = n;
            outl.push_back("  " + m[1].str() + " = add i32 0, 0");
            continue;
        }
        if (std::regex_search(l, m, kGep) && off.count(m[4].str())) {
            const std::string res = m[1].str(), base = m[4].str();
            PTy ty = off[base];
            std::vector<std::string> idx;
            {
                const std::string g5 = m[5].str();
                size_t p = 0;
                std::vector<std::string> parts;
                std::string cur;
                for (char c : g5) {
                    if (c == ',') { parts.push_back(cur); cur.clear(); }
                    else cur += c;
                }
                parts.push_back(cur);
                for (size_t q = 1; q < parts.size(); ++q) idx.push_back(Strip(parts[q]).substr(4));
                (void)p;
            }
            std::vector<std::string> o2;
            std::string cur = base;
            unsigned sz = 0, al = 1;
            if (!lay.Size(ty, &sz, &al)) { *why = lay.error; return false; }
            for (size_t j = 0; j < idx.size(); ++j) {
                const std::string& ix = idx[j];
                const std::string ks = std::to_string(k);
                if (j == 0) {
                    if (ix != "0") {
                        o2.push_back("  %sp.go" + ks + " = mul i32 " + ix + ", " + std::to_string(sz));
                        o2.push_back("  %sp.gp" + ks + " = add i32 " + cur + ", %sp.go" + ks);
                        cur = "%sp.gp" + ks;
                        ++k;
                    }
                    continue;
                }
                if (ty.kind == 'n') ty = ParseTyStr(lay.types[ty.name]);
                if (ty.kind == 's') {
                    const int fi = std::atoi(ix.c_str());
                    unsigned fo = 0;
                    for (int q = 0; q < fi; ++q) {
                        unsigned fsz = 0, fal = 1;
                        if (!lay.Size(ty.f[q], &fsz, &fal)) { *why = lay.error; return false; }
                        if (fo % fal) fo += fal - fo % fal;
                        fo += fsz;
                    }
                    unsigned fsz = 0, fal = 1;
                    if (!lay.Size(ty.f[fi], &fsz, &fal)) { *why = lay.error; return false; }
                    if (fo % fal) fo += fal - fo % fal;
                    o2.push_back("  %sp.gp" + ks + " = add i32 " + cur + ", " + std::to_string(fo));
                    PTy nt = ty.f[fi];
                    ty = nt;
                } else if (ty.kind == 'a') {
                    unsigned esz = 0, eal = 1;
                    if (!lay.Size(ty.f[0], &esz, &eal)) { *why = lay.error; return false; }
                    o2.push_back("  %sp.go" + ks + " = mul i32 " + ix + ", " + std::to_string(esz));
                    o2.push_back("  %sp.gp" + ks + " = add i32 " + cur + ", %sp.go" + ks);
                    PTy nt = ty.f[0];
                    ty = nt;
                } else {
                    *why = "a GEP into a payload leaf";
                    return false;
                }
                cur = "%sp.gp" + ks;
                ++k;
            }
            off[res] = ty;
            outl.insert(outl.end(), o2.begin(), o2.end());
            outl.push_back("  " + res + " = add i32 " + cur + ", 0");
            continue;
        }
        if (std::regex_search(l, m, kLd) && off.count(m[3].str())) {
            std::vector<std::string> o2 = { "  %sp.la" + std::to_string(k) + " = add i32 %sp.pb, " + m[3].str() };
            AfLeafWords(o2, "%sp.la" + std::to_string(k), "m", k, m[2].str(), m[1].str());
            ++k;
            outl.insert(outl.end(), o2.begin(), o2.end());
            continue;
        }
        for (const auto& kv : off) {
            const std::regex use(ReEscape(kv.first) + "\\b");
            if (std::regex_search(l, use)) {
                std::string s = Strip(l);
                *why = "a payload pointer used other than by a GEP or a load: " + s.substr(0, 80);
                return false;
            }
        }
        outl.push_back(l);
    }
    std::vector<std::string> nb;
    if (guard) {
        // An entry nothing branches to (0.124.0: a part A of one block, its
        // query's Proceed loop in Q): the normaliser left it unlabelled, so
        // the code after the guard takes a label of its own.
        const bool labelled = !body.empty() && !body[0].empty() && body[0].back() == ':';
        const std::string lab = labelled ? body[0].substr(0, body[0].size() - 1) : "sp.pbody";
        nb.push_back("sp.pentry:");
        nb.insert(nb.end(), pre.begin() + (labelled ? 1 : 0), pre.end());
        for (const char* s : { "  %sp.pz = icmp uge i32 %sp.gl, %sp.nn" }) nb.push_back(s);
        nb.push_back("  br i1 %sp.pz, label %sp.pret, label %" + lab);
        nb.push_back("");
        nb.push_back("sp.pret:");
        nb.push_back("  ret void");
        nb.push_back("");
        nb.push_back(lab + ":");
    } else {
        nb = pre;
    }
    nb.insert(nb.end(), t.begin(), t.end());
    nb.insert(nb.end(), outl.begin(), outl.end());
    std::vector<std::string> res(lines.begin(), lines.begin() + d + 1);
    res.insert(res.end(), nb.begin(), nb.end());
    res.insert(res.end(), lines.begin() + end, lines.end());
    const std::regex kDecl("^declare " + ReEscape(ptype) + "\\* @dx\\.op\\.getMeshPayload\\.");
    std::vector<std::string> fin;
    for (const auto& l : res)
        if (!std::regex_search(l, kDecl)) fin.push_back(l);
    *out = Join(fin);
    return true;
}

bool AfFedPayload(const std::vector<std::string>& lines, const std::string& ptype, const PayLayout& lay,
                  std::string* out, unsigned* pb, std::string* why);

bool AsFedMesh(const std::string& text, const std::string& ptype, std::string* out, unsigned* pb, std::string* why) {
    PayLayout lay;
    if (!lay.Init(text, ptype)) { *why = lay.error; return false; }
    auto lines = llm::SplitLines(text);
    std::vector<std::string> key = { "  %sp.pp = call " + std::string(kPayT) +
                                     "* @dx.op.getMeshPayload.struct.sp_pay(i32 170)  ; GetMeshPayload()" };
    const char* names[3] = { "kb", "kx", "ky" };
    for (int c = 0; c < 3; ++c) {
        const std::string n = names[c];
        key.push_back("  %sp." + n + "p = getelementptr inbounds " + kPayT + ", " + kPayT +
                      "* %sp.pp, i32 0, i32 1, i32 " + std::to_string(c));
        key.push_back("  %sp." + n + " = load i32, i32* %sp." + n + "p, align 4");
    }
    const std::vector<std::string> flat = { "  %sp.l1 = mul i32 %sp.g2, %sp.ky", "  %sp.l2 = add i32 %sp.l1, %sp.g1",
                                            "  %sp.l3 = mul i32 %sp.l2, %sp.kx", "  %sp.l4 = add i32 %sp.l3, %sp.g0",
                                            "  %sp.gl = add i32 %sp.l4, %sp.kb" };
    size_t at = 0;
    while (at < lines.size() && !StartsWith(lines[at], "  %sp.l1 = mul i32 %sp.g2, %sp.gy")) ++at;
    if (at + 3 >= lines.size() || !StartsWith(lines[at + 1], "  %sp.l2 = ") ||
        !StartsWith(lines[at + 2], "  %sp.l3 = ") || !StartsWith(lines[at + 3], "  %sp.gl = ")) {
        *why = "part B with no group flattening where the split puts it";
        return false;
    }
    lines.erase(lines.begin() + at, lines.begin() + at + 4);
    std::vector<std::string> kf = key;
    kf.insert(kf.end(), flat.begin(), flat.end());
    lines.insert(lines.begin() + at, kf.begin(), kf.end());
    return AfFedPayload(lines, ptype, lay, out, pb, why);
}

// asfed.py's _fed_payload: a mesh shader's payload reads made reads of field
// 0 of the shim's payload (%sp.pp, which `lines` define), its type and size
// set.
bool AfFedPayload(const std::vector<std::string>& lines, const std::string& ptype, const PayLayout& lay,
                  std::string* out, unsigned* pb, std::string* why) {
    const std::regex kPay("^  (%[\\w.$-]+) = call " + ReEscape(ptype) +
                          "\\* @dx\\.op\\.getMeshPayload\\.[\\w.$-]+\\(i32 170\\)");
    const std::regex kDecl("^declare " + ReEscape(ptype) + "\\* @dx\\.op\\.getMeshPayload\\.[\\w.$-]+\\(i32\\)(.*)$");
    std::vector<std::string> o;
    for (const auto& l : lines) {
        std::smatch m;
        if (StartsWith(l, "  %sp.n2 = ")) {
            AfLoad(o, "20", "%sp.nn");
            o.push_back("  %sp.n2 = add i32 %sp.nn, 0");
            continue;
        }
        if (std::regex_search(l, m, kPay)) {
            o.push_back("  " + m[1].str() + " = getelementptr inbounds " + kPayT + ", " + kPayT +
                        "* %sp.pp, i32 0, i32 0");
            continue;
        }
        if (std::regex_search(l, m, kDecl)) {
            o.push_back("declare " + std::string(kPayT) + "* @dx.op.getMeshPayload.struct.sp_pay(i32)" + m[1].str());
            continue;
        }
        o.push_back(l);
    }
    bool declared = false;
    for (const auto& l : o)
        if (StartsWith(l, "declare " + std::string(kPayT) + "* @dx.op.getMeshPayload.struct.sp_pay(")) declared = true;
    if (!declared) {
        // Part B reads the payload only for the key: declared here, readonly.
        static const std::regex kRo(R"(^attributes (#\d+) = \{ nounwind readonly \})");
        static const std::regex kAt(R"(^attributes #(\d+) = )");
        std::string attr;
        for (const auto& l : o) {
            std::smatch m;
            if (attr.empty() && std::regex_search(l, m, kRo)) attr = m[1].str();
        }
        if (attr.empty()) {
            int mx = -1, lastA = -1;
            for (size_t k = 0; k < o.size(); ++k) {
                std::smatch m;
                if (std::regex_search(o[k], m, kAt)) {
                    mx = (std::max)(mx, std::stoi(m[1].str()));
                    lastA = (int)k;
                }
            }
            attr = "#" + std::to_string(mx + 1);
            o.insert(o.begin() + lastA + 1, "attributes " + attr + " = { nounwind readonly }");
        }
        int lastD = -1;
        for (size_t k = 0; k < o.size(); ++k)
            if (StartsWith(o[k], "declare ")) lastD = (int)k;
        const std::vector<std::string> d = { "", "; Function Attrs: nounwind readonly",
                                             "declare " + std::string(kPayT) +
                                                 "* @dx.op.getMeshPayload.struct.sp_pay(i32) " + attr };
        o.insert(o.begin() + lastD + 1, d.begin(), d.end());
    }
    int last = -1;
    for (size_t k = 0; k < o.size(); ++k)
        if (AfIsType(o[k])) last = (int)k;
    o.insert(o.begin() + last + 1, std::string(kPayT) + " = type { " + ptype + ", [4 x i32] }");
    std::string t2 = Join(o);
    int nid = -1;
    std::vector<std::string> f;
    if (!AfState(t2, 9, &nid, &f) || f.size() < 5) { *why = "part B with no mesh state"; return false; }
    f[4] = "i32 " + std::to_string(lay.size + 16);
    *out = SetNode(t2, nid, JoinComma(f));
    *pb = lay.size;
    return true;
}

namespace {

struct DmSite {
    int line = -1;
    std::string x, y, z, type, global;
};

bool AfDispatchMesh(const std::vector<std::string>& lines, DmSite* s, std::string* why) {
    static const std::regex kDm(
        R"RX(^  call void @dx\.op\.dispatchMesh\.[\w.$-]+\(i32 173, i32 ([^,]+), i32 ([^,]+), i32 ([^,]+), (%[\w.$-]+) addrspace\(3\)\* (?:nonnull )?(@"[^"]+"|@[\w.$-]+)\))RX");
    int n = 0;
    for (size_t k = 0; k < lines.size(); ++k) {
        std::smatch m;
        if (std::regex_search(lines[k], m, kDm)) {
            if (!n) {
                s->line = (int)k;
                s->x = m[1].str();
                s->y = m[2].str();
                s->z = m[3].str();
                s->type = m[4].str();
                s->global = m[5].str();
            }
            ++n;
        }
    }
    if (n != 1) {
        *why = "an amplification shader with " + std::to_string(n) +
               " DispatchMesh calls in front of a RayQuery mesh shader";
        return false;
    }
    return true;
}

}  // namespace

bool AsCapture(const std::string& text0, std::string* out, unsigned* pb, std::string* why) {
    std::string text;
    AmpBack back;
    if (!AsAsCs(AfWithResources(text0), &text, &back, why)) return false;
    const bool sm66 = Sm66Any(text);
    llm::Module mod(text);
    if (mod.functions.empty()) { *why = "no function"; return false; }
    const llm::Function& fn = mod.functions[0];
    const auto lines = llm::SplitLines(text);
    DmSite s;
    if (!AfDispatchMesh(lines, &s, why)) return false;
    PayLayout lay;
    if (!lay.Init(text, s.type)) { *why = lay.error; return false; }
    std::vector<std::string> body(lines.begin() + fn.index + 1, lines.begin() + fn.endIndex);
    const int at = s.line - fn.index - 1;
    std::vector<std::string> o = { "  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)" };
    AfLoad(o, "0", "%sp.cx");
    AfLoad(o, "4", "%sp.cy");
    for (int c = 0; c < 3; ++c)
        o.push_back("  %sp.c" + std::to_string(c) + " = call i32 @dx.op.groupId.i32(i32 94, i32 " + std::to_string(c) +
                    ")  ; GroupId(component)");
    for (const char* l : { "  %sp.cf1 = mul i32 %sp.c2, %sp.cy", "  %sp.cf2 = add i32 %sp.cf1, %sp.c1",
                           "  %sp.cf3 = mul i32 %sp.cf2, %sp.cx", "  %sp.cf = add i32 %sp.cf3, %sp.c0" })
        o.push_back(l);
    o.push_back("  %sp.cr0 = mul i32 %sp.cf, " + std::to_string(16 + lay.size));
    o.push_back("  %sp.cr = add i32 %sp.cr0, 16");
    const std::string dims[3] = { s.x, s.y, s.z };
    for (int c = 0; c < 3; ++c) {
        o.push_back("  %sp.cd" + std::to_string(c) + " = add i32 %sp.cr, " + std::to_string(4 * c));
        AfStore(o, "%sp.cd" + std::to_string(c), dims[c]);
    }
    for (size_t j = 0; j < lay.leaves.size(); ++j) {
        const PayLeaf& lf = lay.leaves[j];
        const std::string js = std::to_string(j);
        unsigned sz = 0, al = 1;
        ScalarSize(lf.scalar, &sz, &al);
        o.push_back("  %sp.cp" + js + " = getelementptr inbounds " + s.type + ", " + s.type + " addrspace(3)* " +
                    s.global + ", i32 0" + (lf.path.empty() ? std::string() : ", " + AfPath(lf.path)));
        o.push_back("  %sp.cv" + js + " = load " + lf.scalar + ", " + lf.scalar + " addrspace(3)* %sp.cp" + js +
                    ", align " + std::to_string(al));
        o.push_back("  %sp.co" + js + " = add i32 %sp.cr, " + std::to_string(16 + lf.off));
        AfWordStores(o, "%sp.co" + js, "c", (int)j, lf.scalar, "%sp.cv" + js);
    }
    body.erase(body.begin() + at);
    body.insert(body.begin() + at, o.begin(), o.end());
    const size_t first = (!body.empty() && !body[0].empty() && body[0].back() == ':') ? 1 : 0;
    const auto h = AfHandle(sm66);
    body.insert(body.begin() + first, h.begin(), h.end());
    if (!MakeModule(text, fn, body, sm66, out, why)) return false;
    *pb = lay.size;
    return true;
}

// Part B of a RayQuery amplification shader's split (0.118.0, its query not
// in a loop) as the capture in front of a split RayQuery mesh shader: its own
// scratch buffer moved to u1 and its handle renamed (%sp.sh, at 6.6
// %sp.shb), then AsCapture's capture, which takes u0.
bool AsCapturePart(const std::string& text0, std::string* out, unsigned* pb, std::string* why) {
    static const std::regex kAs(R"RX(^!\d+ = !\{!"as", i32 \d+, i32 \d+\})RX");
    bool amp = false;
    for (const auto& l : llm::SplitLines(text0))
        if (std::regex_search(l, kAs)) { amp = true; break; }
    if (!amp) {
        *why = "the part after the amplification shader's query is not an amplification shader";
        return false;
    }
    std::string text;
    if (!ScratchRegister(text0, 1, &text, why)) return false;
    auto nameEnd = [&](size_t at) {
        return at >= text.size() || !(std::isalnum((unsigned char)text[at]) || text[at] == '_' || text[at] == '.' ||
                                      text[at] == '$' || text[at] == '-');
    };
    for (size_t at = text.find("%sp.sh"); at != std::string::npos; at = text.find("%sp.sh", at + 1))
        if (nameEnd(at + 6) || (text[at + 6] == 'b' && nameEnd(at + 7)))
        {
            *why = "the part after the amplification shader's query already names %sp.sh";
            return false;
        }
    std::string r;
    r.reserve(text.size() + 64);
    for (size_t at = 0;;) {
        const size_t h = text.find("%sp.h", at);
        if (h == std::string::npos) { r.append(text, at, std::string::npos); break; }
        r.append(text, at, h - at);
        const bool plain = nameEnd(h + 5), b = !plain && text[h + 5] == 'b' && nameEnd(h + 6);
        if (plain || b) {
            r += b ? "%sp.shb" : "%sp.sh";
            at = h + (b ? 6 : 5);
        } else {
            r += "%sp.h";
            at = h + 5;
        }
    }
    return AsCapture(r, out, pb, why);
}

bool AsReplay(const std::string& text0, unsigned K, unsigned NT, unsigned G, std::string* out, unsigned* pb,
              std::string* why) {
    const std::string text = AfWithResources(text0);
    const bool sm66 = Sm66Any(text);
    const auto lines = llm::SplitLines(text);
    DmSite s;
    if (!AfDispatchMesh(lines, &s, why)) return false;
    PayLayout lay;
    if (!lay.Init(text, s.type)) { *why = lay.error; return false; }
    std::vector<std::string> o = { "entry:" };
    const auto h = AfHandle(sm66);
    o.insert(o.end(), h.begin(), h.end());
    AfTables(o, K, NT, G);
    AfLoad(o, "%sp.pt", "%sp.cx");
    o.push_back("  %sp.py = add i32 %sp.pt, 4");
    AfLoad(o, "%sp.py", "%sp.cy");
    for (int c = 0; c < 3; ++c)
        o.push_back("  %sp.c" + std::to_string(c) + " = call i32 @dx.op.groupId.i32(i32 94, i32 " + std::to_string(c) +
                    ")  ; GroupId(component)");
    for (const char* l : { "  %sp.cf1 = mul i32 %sp.c2, %sp.cy", "  %sp.cf2 = add i32 %sp.cf1, %sp.c1",
                           "  %sp.cf3 = mul i32 %sp.cf2, %sp.cx", "  %sp.cf = add i32 %sp.cf3, %sp.c0" })
        o.push_back(l);
    o.push_back("  %sp.cr0 = mul i32 %sp.cf, " + std::to_string(16 + lay.size));
    o.push_back("  %sp.cr1 = add i32 %sp.cr0, %sp.pt");
    o.push_back("  %sp.cr = add i32 %sp.cr1, 16");
    const char* rn[4] = { "mx", "my", "mz", "mb" };
    for (int c = 0; c < 4; ++c) {
        o.push_back("  %sp.rd" + std::to_string(c) + " = add i32 %sp.cr, " + std::to_string(4 * c));
        AfLoad(o, "%sp.rd" + std::to_string(c), std::string("%sp.") + rn[c]);
    }
    for (size_t j = 0; j < lay.leaves.size(); ++j) {
        const PayLeaf& lf = lay.leaves[j];
        const std::string js = std::to_string(j);
        unsigned sz = 0, al = 1;
        ScalarSize(lf.scalar, &sz, &al);
        o.push_back("  %sp.ro" + js + " = add i32 %sp.cr, " + std::to_string(16 + lf.off));
        const std::string v = AfLeafWords(o, "%sp.ro" + js, "r", (int)j, lf.scalar);
        o.push_back("  %sp.rp" + js + " = getelementptr inbounds " + kPayT + ", " + kPayT +
                    " addrspace(3)* @sp.rpay, i32 0, i32 0" + (lf.path.empty() ? std::string() : ", " + AfPath(lf.path)));
        o.push_back("  store " + lf.scalar + " " + v + ", " + lf.scalar + " addrspace(3)* %sp.rp" + js + ", align " +
                    std::to_string(al));
    }
    const char* kn[3] = { "mb", "mx", "my" };
    for (int c = 0; c < 3; ++c) {
        const std::string cs = std::to_string(c);
        o.push_back("  %sp.kp" + cs + " = getelementptr inbounds " + kPayT + ", " + kPayT +
                    " addrspace(3)* @sp.rpay, i32 0, i32 1, i32 " + cs);
        o.push_back(std::string("  store i32 %sp.") + kn[c] + ", i32 addrspace(3)* %sp.kp" + cs + ", align 4");
    }
    o.push_back("  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)");
    o.push_back("  call void @dx.op.dispatchMesh.struct.sp_pay(i32 173, i32 %sp.mx, i32 %sp.my, i32 %sp.mz, " +
                std::string(kPayT) + " addrspace(3)* @sp.rpay)  ; DispatchMesh(threadGroupCountX,threadGroupCountY,"
                "threadGroupCountZ,payload)");
    o.push_back("  ret void");
    const std::regex kDecl("^declare void @dx\\.op\\.dispatchMesh\\.[\\w.$-]+\\(i32, i32, i32, i32, " + ReEscape(s.type) +
                           " addrspace\\(3\\)\\*\\)(.*)$");
    std::vector<std::string> outl;
    for (const auto& l0 : lines) {
        std::smatch m;
        std::string l = l0;
        if (std::regex_search(l0, m, kDecl))
            l = "declare void @dx.op.dispatchMesh.struct.sp_pay(i32, i32, i32, i32, " + std::string(kPayT) +
                " addrspace(3)*)" + m[1].str();
        outl.push_back(l);
    }
    int last = -1;
    for (size_t k = 0; k < outl.size(); ++k)
        if (AfIsType(outl[k])) last = (int)k;
    const std::vector<std::string> ins = {
        std::string(kPayT) + " = type { " + s.type + ", [4 x i32] }", "",
        "@sp.rpay = internal addrspace(3) global " + std::string(kPayT) + " undef, align " +
            std::to_string((std::max)(4u, lay.align)) };
    outl.insert(outl.begin() + last + 1, ins.begin(), ins.end());
    const std::string t2 = Join(outl);
    llm::Module mod(t2);
    if (mod.functions.empty()) { *why = "no function"; return false; }
    std::string t3;
    if (!MakeModule(t2, mod.functions[0], o, sm66, &t3, why)) return false;
    int nid = -1;
    std::vector<std::string> f;
    if (!AfState(t3, 10, &nid, &f) || f.size() < 2) { *why = "the replay with no amplification state"; return false; }
    f[1] = "i32 " + std::to_string(lay.size + 16);
    *out = SetNode(t3, nid, JoinComma(f));
    *pb = lay.size;
    return true;
}

namespace {

// asfed.py's _spbar: #SPBAR resolved as MakeModule does.
std::string AfSpbar(std::string t) {
    if (t.find("#SPBAR") == std::string::npos) return t;
    static const std::regex kAm(R"(^attributes (#\d+) = \{ noduplicate nounwind \})");
    std::string rep;
    std::smatch m;
    for (const auto& l : llm::SplitLines(t))
        if (std::regex_search(l, m, kAm)) { rep = m[1].str(); break; }
    if (rep.empty()) {
        static const std::regex kId(R"(^attributes #(\d+) = )");
        int mx = -1, last = -1;
        auto ls = llm::SplitLines(t);
        for (int k = 0; k < (int)ls.size(); ++k)
            if (std::regex_search(ls[k], m, kId)) { mx = (std::max)(mx, std::stoi(m[1].str())); last = k; }
        rep = "#" + std::to_string(mx + 1);
        ls.insert(ls.begin() + last + 1, "attributes " + rep + " = { noduplicate nounwind }");
        t = Join(ls);
    }
    for (size_t p = t.find("#SPBAR"); p != std::string::npos; p = t.find("#SPBAR", p)) t.replace(p, 6, rep);
    return t;
}

std::string AfTrim(std::string v) {
    while (!v.empty() && v.front() == ' ') v.erase(0, 1);
    while (!v.empty() && v.back() == ' ') v.pop_back();
    return v;
}

}  // namespace

// An amplification shader in front of a mesh shader with no query, before a
// split RayQuery pixel shader (0.122.0): asfed.py's as_key.
bool AsKey(const std::string& text, std::string* out, std::string* why) {
    if (!HasShaderModel(text, "as")) { *why = "an amplification shader expected"; return false; }
    auto lines = llm::SplitLines(text);
    DmSite s;
    if (!AfDispatchMesh(lines, &s, why)) return false;
    PayLayout lay;
    if (!lay.Init(text, s.type)) { *why = lay.error; return false; }
    if (lay.size + 16 > 16384) {
        *why = "an amplification shader whose payload of " + std::to_string(lay.size) +
               " bytes leaves no room for the key (16384 bytes at most)";
        return false;
    }
    const std::string bar = "  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)";
    std::vector<std::string> o = { bar };
    for (size_t j = 0; j < lay.leaves.size(); ++j) {
        const PayLeaf& lf = lay.leaves[j];
        const std::string js = std::to_string(j);
        unsigned sz = 0, al = 1;
        ScalarSize(lf.scalar, &sz, &al);
        const std::string pp = lf.path.empty() ? std::string() : ", " + AfPath(lf.path);
        const std::string as = std::to_string(al);
        o.push_back("  %sp.ap" + js + " = getelementptr inbounds " + s.type + ", " + s.type + " addrspace(3)* " +
                    s.global + ", i32 0" + pp);
        o.push_back("  %sp.av" + js + " = load " + lf.scalar + ", " + lf.scalar + " addrspace(3)* %sp.ap" + js +
                    ", align " + as);
        o.push_back("  %sp.aq" + js + " = getelementptr inbounds " + kPayT + ", " + kPayT +
                    " addrspace(3)* @sp.kpay, i32 0, i32 0" + pp);
        o.push_back("  store " + lf.scalar + " %sp.av" + js + ", " + lf.scalar + " addrspace(3)* %sp.aq" + js +
                    ", align " + as);
    }
    for (int c = 0; c < 3; ++c)
        o.push_back("  %sp.a" + std::to_string(c) + " = call i32 @dx.op.groupId.i32(i32 94, i32 " + std::to_string(c) +
                    ")  ; GroupId(component)");
    o.push_back("  %sp.ah = shl i32 %sp.a1, 16");
    o.push_back("  %sp.aw = or i32 %sp.a0, %sp.ah");
    const std::string x = AfTrim(s.x), y = AfTrim(s.y), z = AfTrim(s.z);
    const std::string vals[4] = { "%sp.aw", "%sp.a2", x, y };
    for (int c = 0; c < 4; ++c) {
        const std::string cs = std::to_string(c);
        o.push_back("  %sp.ak" + cs + " = getelementptr inbounds " + kPayT + ", " + kPayT +
                    " addrspace(3)* @sp.kpay, i32 0, i32 1, i32 " + cs);
        o.push_back("  store i32 " + vals[c] + ", i32 addrspace(3)* %sp.ak" + cs + ", align 4");
    }
    o.push_back(bar);
    o.push_back("  call void @dx.op.dispatchMesh.struct.sp_pay(i32 173, i32 " + x + ", i32 " + y + ", i32 " + z + ", " +
                std::string(kPayT) + " addrspace(3)* @sp.kpay)  ; DispatchMesh(threadGroupCountX,threadGroupCountY,"
                "threadGroupCountZ,payload)");
    lines.erase(lines.begin() + s.line);
    lines.insert(lines.begin() + s.line, o.begin(), o.end());
    const std::regex kDecl("^declare void @dx\\.op\\.dispatchMesh\\.[\\w.$-]+\\(i32, i32, i32, i32, " + ReEscape(s.type) +
                           " addrspace\\(3\\)\\*\\)(.*)$");
    std::vector<std::string> outl;
    for (const auto& l0 : lines) {
        std::smatch m;
        std::string l = l0;
        if (std::regex_search(l0, m, kDecl))
            l = "declare void @dx.op.dispatchMesh.struct.sp_pay(i32, i32, i32, i32, " + std::string(kPayT) +
                " addrspace(3)*)" + m[1].str();
        outl.push_back(l);
    }
    int last = -1;
    for (size_t k = 0; k < outl.size(); ++k)
        if (AfIsType(outl[k])) last = (int)k;
    const std::vector<std::string> ins = {
        std::string(kPayT) + " = type { " + s.type + ", [4 x i32] }", "",
        "@sp.kpay = internal addrspace(3) global " + std::string(kPayT) + " undef, align " +
            std::to_string((std::max)(4u, lay.align)) };
    outl.insert(outl.begin() + last + 1, ins.begin(), ins.end());
    Declare(outl, { { "@dx.op.groupId.i32(", "declare i32 @dx.op.groupId.i32(i32, i32) #RQNONE" },
                    { "@dx.op.barrier(", "declare void @dx.op.barrier(i32, i32) #SPBAR" } });
    std::string err;
    const std::string t3 = ResolveAttrs(AfSpbar(Join(outl)), &err);
    if (!err.empty()) { *why = err; return false; }
    int nid = -1;
    std::vector<std::string> f;
    if (!AfState(t3, 10, &nid, &f) || f.size() < 2) { *why = "an amplification shader with no amplification state"; return false; }
    f[1] = "i32 " + std::to_string(lay.size + 16);
    *out = SetNode(t3, nid, JoinComma(f));
    return true;
}

// The mesh shader with no query behind it (0.122.0): asfed.py's ms_askey.
bool MsAsKey(const std::string& text0, std::string* out, std::string* why) {
    if (!HasShaderModel(text0, "ms")) { *why = "a mesh shader expected"; return false; }
    std::string text = text0, ptype;
    if (!AsFedMeshPayload(text, &ptype)) {
        const unsigned pbd = AsFedDeclaredPayload(text);
        if (!pbd) {
            *why = "a mesh shader declaring no payload behind an amplification shader (D3D12 refuses that pipeline: "
                   "the payload sizes differ)";
            return false;
        }
        ptype = kUnreadPay;
        std::string t2;
        if (!AsFedWithUnread(text, pbd, &t2, why)) return false;
        text = t2;
    }
    PayLayout lay;
    if (!lay.Init(text, ptype)) { *why = lay.error; return false; }
    auto lines = llm::SplitLines(text);
    size_t fi = 0;
    while (fi < lines.size() && !StartsWith(lines[fi], "define void @")) ++fi;
    if (fi == lines.size()) { *why = "a mesh shader with no function"; return false; }
    size_t at = fi + 1;
    if (at < lines.size() && !lines[at].empty() && lines[at].back() == ':') ++at;
    std::vector<std::string> nw = { "  %sp.pp = call " + std::string(kPayT) +
                                    "* @dx.op.getMeshPayload.struct.sp_pay(i32 170)  ; GetMeshPayload()" };
    for (int c = 0; c < 4; ++c) {
        const std::string cs = std::to_string(c);
        nw.push_back("  %sp.kw" + cs + "p = getelementptr inbounds " + kPayT + ", " + kPayT +
                     "* %sp.pp, i32 0, i32 1, i32 " + cs);
        nw.push_back("  %sp.kw" + cs + " = load i32, i32* %sp.kw" + cs + "p, align 4");
    }
    for (int c = 0; c < 3; ++c)
        nw.push_back("  %sp.g" + std::to_string(c) + " = call i32 @dx.op.groupId.i32(i32 94, i32 " + std::to_string(c) +
                     ")  ; GroupId(component)");
    for (const char* l : { "  %sp.l1 = mul i32 %sp.g2, %sp.kw3", "  %sp.l2 = add i32 %sp.l1, %sp.g1",
                           "  %sp.l3 = mul i32 %sp.l2, %sp.kw2", "  %sp.l4 = add i32 %sp.l3, %sp.g0",
                           "  %sp.kgx = add i32 %sp.kw0, 0", "  %sp.kl = shl i32 %sp.l4, 16",
                           "  %sp.kgyz = or i32 %sp.kw1, %sp.kl", "  %sp.kh0 = lshr i32 %sp.l4, 16",
                           "  %sp.kh = shl i32 %sp.kh0, 8" })
        nw.push_back(l);
    lines.insert(lines.begin() + at, nw.begin(), nw.end());
    std::string t2;
    unsigned pb = 0;
    if (!AfFedPayload(lines, ptype, lay, &t2, &pb, why)) return false;
    auto l2 = llm::SplitLines(t2);
    Declare(l2, { { "@dx.op.groupId.i32(", "declare i32 @dx.op.groupId.i32(i32, i32) #RQNONE" } });
    std::string err;
    *out = ResolveAttrs(Join(l2), &err);
    if (!err.empty()) { *why = err; return false; }
    return true;
}
