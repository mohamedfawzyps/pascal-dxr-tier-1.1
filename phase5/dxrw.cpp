// CLI for the C++ rewriter port, so it can be held against the Python original.
//
//   dxrw lower <in.ll> <out.ll>        lower a RayQuery module
//   dxrw analyze <in.ll>               print what the analysis found
//   dxrw rewrite <in.dxil> <out.dxil>  the WHOLE path a proxy would take:
//                                      container in, signed container out
//
// The port's correctness bar is BYTE-IDENTICAL output to
// phase5/rewriter/dxrewrite.py on every case in the regression. That is a far
// stronger oracle than "it renders correctly", and it is why this exists.
#define _CRT_SECURE_NO_WARNINGS
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../proxy/rewriter/ll_model.h"
#include "../proxy/rewriter/nvapi_fold.h"
#include "../proxy/rewriter/rg_host.h"
#include "../proxy/rewriter/geom_index.h"
#include "../proxy/rewriter/rq_analyze.h"
#include "../proxy/rewriter/rq_lower.h"
#include "../proxy/rewriter/split.h"
#include "../proxy/rewriter/dxc_host.h"

static bool ReadAll(const char* path, std::string& out) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? (size_t)n : 0);
    size_t got = out.empty() ? 0 : std::fread(&out[0], 1, out.size(), f);
    std::fclose(f);
    return got == out.size();
}

static bool WriteAll(const char* path, const std::string& s) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    size_t put = std::fwrite(s.data(), 1, s.size(), f);
    std::fclose(f);
    return put == s.size();
}

int main(int argc, char** argv) {
    if (argc >= 3 && std::string(argv[1]) == "analyze") {
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string text, why;
        std::printf("\n-- %s --\n", argv[2]);
        if (!rq::FoldNvapi(llm::Normalize(raw), &text, &why)) {
            std::printf("   UNSUPPORTED            : %s\n", why.c_str());
            return 2;
        }
        llm::Module m(text);
        auto a = rq::Analyze(m);
        if (!a.ok) { std::printf("   UNSUPPORTED            : %s\n", a.error.c_str()); return 2; }
        const auto& q = a.query;
        std::printf("   entry function         : %s\n", q.fn->name.c_str());
        std::printf("   query handle           : %s\n", q.handle.c_str());
        std::printf("   combined ray flags     : %d (%s)\n", q.RayFlags(),
                    rq::FlagNames(q.RayFlags()).c_str());
        std::printf("   Proceed calls          : %zu\n", q.proceeds.size());
        if (q.hasLoop)
            std::printf("   rotated Proceed loop   : header %s, latch %s\n",
                        q.loop.header.c_str(), q.loop.latch.c_str());
        else
            std::printf("   rotated Proceed loop   : none\n");
        std::printf("   PATTERN                : %d, %s\n", q.patternNum,
                    q.patternDesc.c_str());
        return 0;
    }
    if (argc >= 4 && std::string(argv[1]) == "geomidx") {
        // GeometryIndex() in an application's DXR 1.0 library, the C++ half
        // of phase5/rewriter/geomidx.py.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string text, why;
        std::vector<std::string> fns;
        if (!rq::LowerGeometryIndex(llm::Normalize(raw), &text, &fns, &why)) {
            std::printf("UNSUPPORTED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], text)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::string list;
        for (const auto& f : fns) list += (list.empty() ? "" : ", ") + f;
        std::printf("GeometryIndex() read in: %s\n", list.empty() ? "nothing" : list.c_str());
        return 0;
    }
    if (argc >= 4 && std::string(argv[1]) == "shimtrace") {
        // The C++ half of phase5/rewriter/shimtrace.py:
        //   dxrw shimtrace in out R,M ...      literal pairs
        //   dxrw shimtrace in out --copies N   pairs from the shim's table
        //   ... --slots S j,j,...               call n traces scene slot j_n of S
        //   ... --caps c,c,...                  slot j holds c_j scenes, picked by key
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::vector<std::pair<unsigned, unsigned>> pairs;
        unsigned copies = 0, slots = 1;
        std::vector<unsigned> slotOf, caps;
        for (int i = 4; i < argc; ++i) {
            unsigned r = 0, m = 0;
            if (std::string(argv[i]) == "--copies" && i + 1 < argc) copies = (unsigned)std::atoi(argv[++i]);
            else if (std::string(argv[i]) == "--caps" && i + 1 < argc) {
                std::string l = argv[++i];
                for (size_t at = 0; at <= l.size();) {
                    size_t e = l.find(',', at);
                    if (e == std::string::npos) e = l.size();
                    caps.push_back((unsigned)std::atoi(l.substr(at, e - at).c_str()));
                    at = e + 1;
                }
            }
            else if (std::string(argv[i]) == "--slots" && i + 2 < argc) {
                slots = (unsigned)std::atoi(argv[++i]);
                std::string l = argv[++i];
                for (size_t at = 0; at <= l.size();) {
                    size_t e = l.find(',', at);
                    if (e == std::string::npos) e = l.size();
                    slotOf.push_back((unsigned)std::atoi(l.substr(at, e - at).c_str()));
                    at = e + 1;
                }
            }
            else if (std::sscanf(argv[i], "%u,%u", &r, &m) == 2) pairs.emplace_back(r, m);
        }
        std::string text, why;
        int calls = 0;
        if (!rq::RetraceToShimScene(llm::Normalize(raw), pairs, copies, slotOf, slots, caps, &text, &calls, &why)) {
            std::printf("UNSUPPORTED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], text)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("TraceRay calls pointed at the shim scene: %d\n", calls);
        return 0;
    }
    if (argc >= 4 && std::string(argv[1]) == "lower") {
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string text, why;
        if (!rq::FoldNvapi(llm::Normalize(raw), &text, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        llm::Module m(text);
        auto a = rq::Analyze(m);
        if (!a.ok) { std::fprintf(stderr, "REFUSED: %s\n", a.error.c_str()); return 2; }
        auto l = rq::Lower(m, a.query);
        if (!l.ok) { std::fprintf(stderr, "REFUSED: %s\n", l.error.c_str()); return 2; }
        if (!WriteAll(argv[3], l.text)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("lowered %s -> %s (pattern %d, %s)\n", argv[2], argv[3],
                    a.query.patternNum, a.query.patternDesc.c_str());
        return 0;
    }
    if (argc >= 6 && std::string(argv[1]) == "split") {
        // A RayQuery compute shader beside groupshared memory, barriers or
        // wave ops, split at its query (0.84.0): <in.ll> <a.ll> <q.ll> <b.ll>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        // Folded first, as the proxy does: the NVAPI fold and the stepping of
        // a query whose Proceed body the split must run in compute (0.90.0).
        std::string folded, why;
        if (!rq::FoldNvapi(llm::Normalize(raw), &folded, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        // [vsrows]: the rows the vertex shader's outputs take, for a pixel
        // shader (0.92.0).
        auto s = rq::SplitAtQuery(folded, argc >= 7 ? std::atoi(argv[6]) : 0,
                                  argc >= 8 && std::string(argv[7]) == "gs",
                                  argc >= 8 && std::string(argv[7]) == "tess");
        if (!s.ok) { std::fprintf(stderr, "REFUSED: %s\n", s.error.c_str()); return 2; }
        if (!WriteAll(argv[3], s.a) || !WriteAll(argv[4], s.q) || !WriteAll(argv[5], s.b) ||
            (!s.f.empty() && !WriteAll((std::string(argv[5]) + ".f").c_str(), s.f))) {
            std::printf("cannot write the parts\n");
            return 1;
        }
        std::string saved;
        for (const auto& n : s.saved) saved += (saved.empty() ? "" : ", ") + n;
        std::printf("split %s: %u dwords a thread (%u values stored), %u a group (%s)%s%s\n", argv[2], s.K,
                    s.stored, s.G, saved.empty() ? "no groupshared saved" : saved.c_str(),
                    s.loops ? ", in a loop" : "",
                    s.pixel ? (", the instance at row " + std::to_string(s.instRow)).c_str() : "");
        return 0;
    }
    if (argc >= 5 && std::string(argv[1]) == "scratchreg") {
        // A split part's node pool at u<reg> (0.101.0): <in.ll> <out.ll> <reg>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string out, why;
        if (!rq::ScratchRegister(raw, std::atoi(argv[4]), &out, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("scratchreg %s -> %s, the scratch buffer at u%d\n", argv[2], argv[3], std::atoi(argv[4]));
        return 0;
    }
    if (argc >= 5 && std::string(argv[1]) == "mskey") {
        // The mesh shader before a split pixel shader, writing the key
        // (0.108.0): <in.ll> <out.ll> <row>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        const std::string text = llm::Normalize(raw);
        std::string out, why;
        if (!rq::MsKey(text, std::atoi(argv[4]), &out, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("key %s -> %s, the key out at row %d (outputs %d rows)\n", argv[2], argv[3], std::atoi(argv[4]),
                    rq::MeshRows(text));
        return 0;
    }
    if (argc >= 6 && std::string(argv[1]) == "gskey") {
        // The geometry shader before a split pixel shader, writing the key
        // (0.98.0): <in.ll> <out.ll> <rowIn> <rowOut>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        const std::string text = llm::Normalize(raw);
        std::string out, why;
        if (!rq::GsKey(text, std::atoi(argv[4]), std::atoi(argv[5]), &out, &why,
                       argc >= 7 && std::string(argv[6]) == "tess")) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("key %s -> %s, the instance in at row %d, the key out at row %d (inputs %d rows, outputs %d)\n",
                    argv[2], argv[3], std::atoi(argv[4]), std::atoi(argv[5]), rq::InRows(text),
                    rq::VsOutputRows(text));
        return 0;
    }
    if (argc >= 6 && (std::string(argv[1]) == "hsinst" || std::string(argv[1]) == "dstess")) {
        // A hull shader passing the instance on, or a domain shader writing
        // its domain point (0.99.0): <in.ll> <out.ll> <rowIn> <rowOut>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        const std::string text = llm::Normalize(raw);
        std::string out, why;
        const bool hs = std::string(argv[1]) == "hsinst";
        if (!(hs ? rq::HsInst : rq::DsTess)(text, std::atoi(argv[4]), std::atoi(argv[5]), &out, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("%s %s -> %s, in at row %d, out at row %d\n", argv[1], argv[2], argv[3], std::atoi(argv[4]),
                    std::atoi(argv[5]));
        return 0;
    }
    if (argc >= 4 && std::string(argv[1]) == "ascapture") {
        // The amplification shader in front of a split RayQuery mesh shader
        // as the capture (0.113.0): <in.ll> <out.ll>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string out, why;
        unsigned pb = 0;
        if (!rq::AsCapture(llm::Normalize(raw), &out, &pb, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("capture %s: payload %u bytes\n", argv[2], pb);
        return 0;
    }
    if (argc >= 4 && std::string(argv[1]) == "aspartcapture") {
        // Part B of a RayQuery amplification shader's split as the capture
        // in front of a split RayQuery mesh shader (0.118.0): <in.ll> <out.ll>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string out, why;
        unsigned pb = 0;
        if (!rq::AsCapturePart(llm::Normalize(raw), &out, &pb, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("part capture %s: payload %u bytes\n", argv[2], pb);
        return 0;
    }
    if (argc >= 4 && std::string(argv[1]) == "askey") {
        // An amplification shader in front of a mesh shader with no query,
        // before a split RayQuery pixel shader (0.122.0): <in.ll> <out.ll>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string out, why;
        if (!rq::AsKey(llm::Normalize(raw), &out, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("amplification key %s -> %s\n", argv[2], argv[3]);
        return 0;
    }
    if (argc >= 5 && std::string(argv[1]) == "msaskey") {
        // The mesh shader behind it (0.122.0): MsAsKey then MsKey at <row>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string mid, out, why;
        if (!rq::MsAsKey(llm::Normalize(raw), &mid, &why) || !rq::MsKey(mid, std::atoi(argv[4]), &out, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("mesh key behind an amplification shader %s -> %s, at row %d\n", argv[2], argv[3],
                    std::atoi(argv[4]));
        return 0;
    }
    if (argc >= 7 && std::string(argv[1]) == "asreplay") {
        // The shim's amplification shader for part B's draw (0.113.0):
        // <in.ll> <out.ll> <K> <NT> <G>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string out, why;
        unsigned pb = 0;
        if (!rq::AsReplay(llm::Normalize(raw), (unsigned)std::atoi(argv[4]), (unsigned)std::atoi(argv[5]),
                          (unsigned)std::atoi(argv[6]), &out, &pb, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("replay %s: payload %u bytes\n", argv[2], pb);
        return 0;
    }
    if (argc >= 4 && std::string(argv[1]) == "quiet") {
        // A stage's UAV writes removed (0.103.0): <in.ll> <out.ll>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string out, why;
        if (!rq::QuietStage(llm::Normalize(raw), &out, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("quiet %s -> %s\n", argv[2], argv[3]);
        return 0;
    }
    if (argc >= 8 && std::string(argv[1]) == "tessgs") {
        // The pass-through geometry shader the shim adds behind tessellation
        // (0.99.0): <ds.ll> <ps.ll> <out.ll> <rowTess> <rowKey> <tri|line|point>
        // [rot] [all] (0.102.0).
        std::string rd, rp;
        if (!ReadAll(argv[2], rd) || !ReadAll(argv[3], rp)) { std::printf("cannot read the stages\n"); return 1; }
        std::string out, why;
        if (!rq::TessGs(llm::Normalize(rd), llm::Normalize(rp), std::atoi(argv[5]), std::atoi(argv[6]),
                        std::string(argv[7]) == "line" ? 2 : std::string(argv[7]) == "point" ? 1 : 3, &out, &why,
                        argc > 8 ? std::atoi(argv[8]) : 0, argc > 9 && std::string(argv[9]) == "all")) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[4], out)) { std::printf("cannot write %s\n", argv[4]); return 1; }
        std::printf("tessgs %s + %s -> %s, the domain point in at row %d, the key out at row %d\n", argv[2], argv[3],
                    argv[4], std::atoi(argv[5]), std::atoi(argv[6]));
        return 0;
    }
    if (argc >= 5 && std::string(argv[1]) == "instvs") {
        // The vertex shader before a split pixel shader, writing its instance
        // at <row> (0.92.0): <in.ll> <out.ll> <row>.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        const std::string text = llm::Normalize(raw);
        std::string out, why;
        if (!rq::InstanceVs(text, std::atoi(argv[4]), &out, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], out)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("instance %s -> %s at row %d (outputs took %d rows)\n", argv[2], argv[3], std::atoi(argv[4]),
                    rq::VsOutputRows(text));
        return 0;
    }
    if (argc >= 6 && std::string(argv[1]) == "pointraygen") {
        // A lowered raygen library made ready for the application's pipeline
        // (0.81.0): <lowered.ll> <out.ll> <queries> <mult>. One scene slot.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string text, why;
        if (!rq::PointRaygenQueries(llm::Normalize(raw), (unsigned)std::atoi(argv[4]),
                                    (unsigned)std::atoi(argv[5]), {}, 1, {}, &text, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[3], text)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("pointed %s -> %s\n", argv[2], argv[3]);
        return 0;
    }
    if (argc >= 6 && std::string(argv[1]) == "lowerraygen") {
        // RayQuery in an application's raygen (0.80.0): <in.ll> <raygen>
        // <lowered.ll> <stripped.ll>. See rghost.py.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        const std::string rg = argv[3];
        const std::string norm = llm::Normalize(raw);
        std::string cs, text, why, strip;
        bool empty = false;
        if (!rq::RaygenAsCs(norm, rg, &cs, &why) || !rq::StripFunction(norm, rg, &strip, &empty, &why) ||
            !rq::FoldNvapi(cs, &text, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        llm::Module m(text);
        auto a = rq::Analyze(m);
        if (!a.ok) { std::fprintf(stderr, "REFUSED: %s\n", a.error.c_str()); return 2; }
        auto l = rq::Lower(m, a.query, rq::RaygenExports(rg));
        if (!l.ok) { std::fprintf(stderr, "REFUSED: %s\n", l.error.c_str()); return 2; }
        // A closest-hit or miss gets its own signature and entry back (0.82.0).
        if (!rq::RestoreFunction(l.text, cs, norm, rg, &l.text, &why)) {
            std::fprintf(stderr, "REFUSED: %s\n", why.c_str());
            return 2;
        }
        if (!WriteAll(argv[4], l.text)) { std::printf("cannot write %s\n", argv[4]); return 1; }
        if (!empty && !WriteAll(argv[5], strip)) { std::printf("cannot write %s\n", argv[5]); return 1; }
        std::printf("lowered %s -> %s (%s)%s\n", rg.c_str(), argv[4], a.query.patternDesc.c_str(),
                    empty ? ", the library's only shader" : "");
        return 0;
    }
    if (argc >= 4 && std::string(argv[1]) == "rewrite") {
        // The path the proxy will take: a container arrives, a signed
        // container comes back, with DXC doing the text conversion at both
        // ends and nothing touching the filesystem in between.
        std::string raw;
        if (!ReadAll(argv[2], raw)) { std::printf("cannot read %s\n", argv[2]); return 1; }
        std::string err;
        if (!dxch::Available(&err)) { std::printf("DXC unavailable: %s\n", err.c_str()); return 1; }

        struct Ctx { int pattern = 0; std::string desc; };
        Ctx ctx;
        auto xform = [](const std::string& in, std::string* out, std::string* why,
                        void* c) -> bool {
            Ctx* x = static_cast<Ctx*>(c);
            std::string text;
            if (!rq::FoldNvapi(llm::Normalize(in), &text, why)) return false;
            llm::Module m(text);
            auto a = rq::Analyze(m);
            if (!a.ok) { *why = a.error; return false; }
            auto l = rq::Lower(m, a.query);
            if (!l.ok) { *why = l.error; return false; }
            x->pattern = a.query.patternNum;
            x->desc = a.query.patternDesc;
            *out = l.text;
            return true;
        };
        std::vector<uint8_t> outBytes;
        if (!dxch::RewriteContainer(raw.data(), raw.size(), xform, &ctx, &outBytes, &err)) {
            std::fprintf(stderr, "REFUSED: %s\n", err.c_str());
            return 2;
        }
        std::string blob(reinterpret_cast<const char*>(outBytes.data()), outBytes.size());
        if (!WriteAll(argv[3], blob)) { std::printf("cannot write %s\n", argv[3]); return 1; }
        std::printf("rewrote %s -> %s (%zu -> %zu bytes, pattern %d, %s)\n",
                    argv[2], argv[3], raw.size(), outBytes.size(), ctx.pattern,
                    ctx.desc.c_str());
        return 0;
    }
    std::printf("usage:\n  dxrw lower <in.ll> <out.ll>\n  dxrw analyze <in.ll>\n"
                "  dxrw rewrite <in.dxil> <out.dxil>\n");
    return 1;
}
