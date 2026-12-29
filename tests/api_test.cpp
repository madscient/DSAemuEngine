// api_test.cpp
// DSAemuEngine の FmEngineApi を DLL 越しに叩く試験。
//   api_test <DSAemuEngine の DLL / .so のパス>
// 失敗した項目があれば終了コードが 0 以外になる。
//
// 新しいチップの振る舞いは、できるかぎり素のコアのチップと同じ書き込みを
// して出力を突き合わせる形で確かめる
// (OPL2EX と OPL2 / Y8950、OPLLEX と OPLL、SSGEX と SSG、SCCEX と SCC、OPLL2 と OPLL)。
// 突き合わせる差分そのものが効いていることも、同じ試験の中で確かめる。

#include "FmEngineApi.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#ifdef _WIN32
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

namespace {

// ---------------------------------------------------------
//  DLL の読み込み
// ---------------------------------------------------------
// 型はヘッダの宣言から取る。エンジンも同じヘッダの宣言に対して定義しているので、
// 引数の食い違いはどちらかのコンパイルで止まる
struct Api {
    decltype(&FmEngine_Create)           Create;
    decltype(&FmEngine_Destroy)          Destroy;
    decltype(&FmEngine_Inquiry)          Inquiry;
    decltype(&FmEngine_GetSupportedChip) GetSupportedChip;
    decltype(&FmEngine_AddChip)          AddChip;
    decltype(&FmEngine_GetChipName)      GetChipName;
    decltype(&FmEngine_GetSampleRate)    GetSampleRate;
    decltype(&FmEngine_Write)            Write;
    decltype(&FmEngine_SetGain)          SetGain;
    decltype(&FmEngine_GetGain)          GetGain;
    decltype(&FmEngine_GetPartCount)     GetPartCount;
    decltype(&FmEngine_GetPartName)      GetPartName;
    decltype(&FmEngine_SetPartGain)      SetPartGain;
    decltype(&FmEngine_GetPartGain)      GetPartGain;
    decltype(&FmEngine_GetMemoryCount)   GetMemoryCount;
    decltype(&FmEngine_GetMemoryName)    GetMemoryName;
    decltype(&FmEngine_SetMemory)        SetMemory;
    decltype(&FmEngine_SetMemoryEx)      SetMemoryEx;
    decltype(&FmEngine_Generate)         Generate;
};

void* openLibrary(const char* path) {
#ifdef _WIN32
    return (void*)LoadLibraryA(path);
#else
    return dlopen(path, RTLD_NOW);
#endif
}

void* findSymbol(void* lib, const char* name) {
#ifdef _WIN32
    return (void*)GetProcAddress((HMODULE)lib, name);
#else
    return dlsym(lib, name);
#endif
}

bool loadApi(const char* path, Api& api) {
    void* lib = openLibrary(path);
    if (!lib) {
        std::printf("cannot load %s\n", path);
        return false;
    }
    bool ok = true;
    auto bind = [&](auto& fn, const char* name) {
        void* p = findSymbol(lib, name);
        if (!p) { std::printf("missing export: %s\n", name); ok = false; }
        std::memcpy(&fn, &p, sizeof(p));
    };
    bind(api.Create,           "FmEngine_Create");
    bind(api.Destroy,          "FmEngine_Destroy");
    bind(api.Inquiry,          "FmEngine_Inquiry");
    bind(api.GetSupportedChip, "FmEngine_GetSupportedChip");
    bind(api.AddChip,          "FmEngine_AddChip");
    bind(api.GetChipName,      "FmEngine_GetChipName");
    bind(api.GetSampleRate,    "FmEngine_GetSampleRate");
    bind(api.Write,            "FmEngine_Write");
    bind(api.SetGain,          "FmEngine_SetGain");
    bind(api.GetGain,          "FmEngine_GetGain");
    bind(api.GetPartCount,     "FmEngine_GetPartCount");
    bind(api.GetPartName,      "FmEngine_GetPartName");
    bind(api.SetPartGain,      "FmEngine_SetPartGain");
    bind(api.GetPartGain,      "FmEngine_GetPartGain");
    bind(api.GetMemoryCount,   "FmEngine_GetMemoryCount");
    bind(api.GetMemoryName,    "FmEngine_GetMemoryName");
    bind(api.SetMemory,        "FmEngine_SetMemory");
    bind(api.SetMemoryEx,      "FmEngine_SetMemoryEx");
    bind(api.Generate,         "FmEngine_Generate");
    // 仕様から外れた関数
    for (const char* name : { "FmEngine_GetPartMask", "FmEngine_GetMemorySize",
                              "FmEngine_GetNativeRate" }) {
        if (findSymbol(lib, name)) { std::printf("stale export: %s\n", name); ok = false; }
    }
    return ok;
}

Api A;
int g_fails = 0;

void check(const std::string& what, bool ok) {
    std::printf("%-72s %s\n", what.c_str(), ok ? "ok" : "FAIL");
    if (!ok) ++g_fails;
}

// ---------------------------------------------------------
//  1 チップだけのエンジンを作り、書き込んで鳴らす
// ---------------------------------------------------------
constexpr uint32_t kRate = 48000;
constexpr uint32_t kFrames = 4800;  // 0.1 秒
// クロックを指定しない試験でチップに渡す値
constexpr uint32_t kClock = 3579545;
// Y8960 が SSG 部に配るクロック
constexpr uint32_t kSsgClock = 1789772;

struct Reg { uint8_t reg, val; uint32_t port = 0; };
using Regs = std::vector<Reg>;

struct Out {
    std::vector<float> l, r;
};

struct Engine {
    FmEngineHandle h = nullptr;
    explicit Engine(uint32_t rate = kRate) : h(A.Create(rate)) {}
    ~Engine() { A.Destroy(h); }
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    uint32_t add(const char* name, uint32_t clock = kClock) {
        uint32_t id = 0xFFFFFFFFu;
        if (A.AddChip(h, name, clock, &id) != FM_OK) {
            std::printf("AddChip(%s) failed\n", name);
            ++g_fails;
        }
        return id;
    }
    void write(uint32_t id, const Regs& regs) {
        for (const auto& r : regs) A.Write(h, id, r.reg, r.val, r.port);
    }
    Out render(uint32_t frames = kFrames) {
        Out o;
        o.l.resize(frames);
        o.r.resize(frames);
        A.Generate(h, o.l.data(), o.r.data(), frames);
        return o;
    }
};

// setup はチップを足したあとの書き込みなどを行う
Out play(const char* chip, const std::function<void(Engine&, uint32_t)>& setup) {
    Engine e;
    uint32_t id = e.add(chip);
    setup(e, id);
    return e.render();
}

Out play(const char* chip, const Regs& regs) {
    return play(chip, [&](Engine& e, uint32_t id) { e.write(id, regs); });
}

Out play(const char* chip, uint32_t clock, const Regs& regs) {
    Engine e;
    uint32_t id = e.add(chip, clock);
    e.write(id, regs);
    return e.render();
}

double rms(const std::vector<float>& v) {
    double acc = 0.0;
    for (float s : v) acc += (double)s * s;
    return std::sqrt(acc / (double)v.size());
}

double maxDiff(const std::vector<float>& a, const std::vector<float>& b) {
    double m = 0.0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i)
        m = std::fmax(m, std::fabs((double)a[i] - (double)b[i]));
    return m;
}

bool same(const Out& a, const Out& b) {
    return a.l == b.l && a.r == b.r;
}

// 3/32768: 振幅で 1 LSB 未満の差を取りこぼさない程度の無音判定
constexpr double kSilent = 1e-4;

bool audible(const Out& o) { return rms(o.l) > kSilent && rms(o.r) > kSilent; }
bool silent(const Out& o) { return rms(o.l) <= kSilent && rms(o.r) <= kSilent; }

bool allZero(const std::vector<float>& v) {
    for (float s : v) if (s != 0.0f) return false;
    return true;
}

bool allEqual(const Out& o, double v) {
    for (size_t i = 0; i < o.l.size(); ++i)
        if (o.l[i] != (float)v || o.r[i] != (float)v) return false;
    return !o.l.empty();
}

// 後半だけを見るのは、レート変換器に残っている止まる前のサンプルが抜けるのを待つため
bool zeroInSecondHalf(const Out& o) {
    auto half = [](const std::vector<float>& v) {
        return std::vector<float>(v.begin() + v.size() / 2, v.end());
    };
    return allZero(half(o.l)) && allZero(half(o.r));
}

// ---------------------------------------------------------
//  レジスタ列
// ---------------------------------------------------------
// YM2413: ch0 にプリセット音色を出す
Regs opllNote(int ch, int voice) {
    return {
        { (uint8_t)(0x30 + ch), (uint8_t)(voice << 4) },  // 音色, 音量最大
        { (uint8_t)(0x10 + ch), 0x40 },
        { (uint8_t)(0x20 + ch), 0x15 },                   // key on, block 2
    };
}

// YM2413: リズムモードで 5 音すべてを鳴らす
Regs opllRhythm() {
    return {
        { 0x16, 0x20 }, { 0x26, 0x05 },
        { 0x17, 0x50 }, { 0x27, 0x05 },
        { 0x18, 0xC0 }, { 0x28, 0x01 },
        { 0x36, 0x00 }, { 0x37, 0x00 }, { 0x38, 0x00 },
        { 0x0E, 0x20 }, { 0x0E, 0x3F },
    };
}

// YM2413: ユーザー音色
Regs opllUserVoice() {
    return {
        { 0x00, 0x21 }, { 0x01, 0x21 }, { 0x02, 0x1E }, { 0x03, 0x0F },
        { 0x04, 0xF3 }, { 0x05, 0xE4 }, { 0x06, 0x24 }, { 0x07, 0x13 },
    };
}

Regs concat(std::initializer_list<Regs> parts) {
    Regs all;
    for (const auto& p : parts) all.insert(all.end(), p.begin(), p.end());
    return all;
}

// OPL 系: 全スロットに音色を入れ、ch0-5 とリズム 5 音を鳴らす。
// wse は 01h の b5 (波形選択の許可)、E0h 系には常にスロットごとに違う値を書く。
// melody が false なら ch0-5 を鳴らさない。rhythm は BDh の下位 5 ビット (鳴らすリズムの音)
Regs oplNotes(bool wse, bool melody = true, uint8_t rhythm = 0x1F) {
    static const uint8_t slotOffsets[] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x08, 0x09, 0x0A,
        0x0B, 0x0C, 0x0D, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
    };
    Regs r = { { 0x01, (uint8_t)(wse ? 0x20 : 0x00) } };
    int i = 0;
    for (uint8_t off : slotOffsets) {
        r.push_back({ (uint8_t)(0x20 + off), 0x01 });
        r.push_back({ (uint8_t)(0x40 + off), 0x10 });
        r.push_back({ (uint8_t)(0x60 + off), 0xF4 });
        r.push_back({ (uint8_t)(0x80 + off), 0x24 });
        r.push_back({ (uint8_t)(0xE0 + off), (uint8_t)(i++ % 4) });
    }
    for (uint8_t ch = 0; ch < 9; ++ch) {
        r.push_back({ (uint8_t)(0xC0 + ch), 0x08 });
        r.push_back({ (uint8_t)(0xA0 + ch), (uint8_t)(0x41 + ch * 0x10) });
    }
    for (uint8_t ch = 0; ch < 6; ++ch)
        r.push_back({ (uint8_t)(0xB0 + ch), (uint8_t)(melody ? 0x31 : 0x11) });  // key on, block 4
    for (uint8_t ch = 6; ch < 9; ++ch)
        r.push_back({ (uint8_t)(0xB0 + ch), 0x11 });      // block 4 (リズムは BDh で鳴らす)
    r.push_back({ 0xBD, (uint8_t)(0x20 | rhythm) });
    return r;
}

// OPL2EX の定位。index は 0-8 が ch0-8 (F6h-FEh)、9 が ADPCM (FFh)
Regs opl2exPan(int index, uint8_t pan) {
    return { { (uint8_t)(0xF6 + index), pan } };
}

// FM の 9 チャンネルを同じ定位にする
Regs opl2exFmPan(uint8_t pan) {
    Regs r;
    for (int ch = 0; ch < 9; ++ch) r.push_back({ (uint8_t)(0xF6 + ch), pan });
    return r;
}

// 左端の倍率はちょうど 1 なので、L が素の OPL2 / Y8950 の出力そのものになる
Regs opl2exHardLeft() {
    return concat({ opl2exFmPan(1), opl2exPan(9, 1) });
}

// ex は左端に置いた OPL2EX、plain は素のチップ (L と R に同じ音を出す)
bool sameOnLeft(const Out& ex, const Out& plain) {
    return ex.l == plain.l && allZero(ex.r);
}

// ADPCM の試験データ。中身に意味は無く、鳴りさえすればよい
std::vector<uint8_t> adpcmData(size_t size) {
    std::vector<uint8_t> d(size);
    uint32_t x = 12345;
    for (auto& b : d) { x = x * 1103515245u + 12345u; b = (uint8_t)(x >> 16); }
    return d;
}

constexpr uint32_t kAdpcmBytes = 4096;

// 開始・終了アドレス。start と bytes は 256K RAM モードの番地 (4 バイト単位で数える)
Regs adpcmRange(uint32_t start, uint32_t bytes) {
    const uint32_t from = start / 4;
    const uint32_t stop = (start + bytes) / 4 - 1;
    return {
        { 0x09, (uint8_t)(from & 0xFF) }, { 0x0A, (uint8_t)(from >> 8) },
        { 0x0B, (uint8_t)(stop & 0xFF) }, { 0x0C, (uint8_t)(stop >> 8) },
    };
}

// reg08 を書いてから開始・終了アドレスを書き、メモリからの再生 (07h = A0h) を始める。
// OPL2EX (Y8960 の RTL) では START だけの 80h は CPU からの直接合成になる。Y8950
// (emu8950) は 07h の MEMORY DATA を見ないので、どちらでも同じ。
// DELTA-N が 8000h なので、既定の bytes は 0.33 秒ぶんで、kFrames では鳴り終わらない
Regs adpcmPlay(uint8_t reg08, uint32_t start = 0, uint32_t bytes = kAdpcmBytes, uint8_t reg07 = 0xA0) {
    return concat({
        { { 0x08, reg08 } },
        adpcmRange(start, bytes),
        { { 0x10, 0x00 }, { 0x11, 0x80 }, { 0x12, 0xFF }, { 0x07, reg07 } },
    });
}

// 07h の REC と MEMORY DATA を立て、0Fh から 0 番地にサンプルを書き込む。
// OPL2EX は終了アドレスまでしか書かないので、先に範囲を書く
Regs adpcmWrite(const std::vector<uint8_t>& data) {
    Regs r = concat({ { { 0x08, 0x00 } }, adpcmRange(0, (uint32_t)data.size()), { { 0x07, 0x60 } } });
    for (uint8_t b : data) r.push_back({ 0x0F, b });
    r.push_back({ 0x07, 0x00 });
    return r;
}

std::function<void(Engine&, uint32_t)> withAdpcm(const Regs& regs, bool load = true) {
    return [regs, load](Engine& e, uint32_t id) {
        if (load) {
            auto data = adpcmData(kAdpcmBytes);
            A.SetMemory(e.h, id, "ADPCM_B", data.data(), (uint32_t)data.size());
        }
        e.write(id, regs);
    };
}

// ---------------------------------------------------------
//  試験
// ---------------------------------------------------------
const char* const kChips[] = {
    "SSG", "OPLL", "OPLLP", "OPLLX", "VRC7", "Y8950", "OPL", "OPL2",
    "SCC", "SCCP", "DCSG", "OPL2EX", "OPLLEX", "SSGEX", "SCCEX", "TRPCM", "KEYCLICK",
    "OPLL2",
};
constexpr uint32_t kChipCount = sizeof(kChips) / sizeof(kChips[0]);

// kChips を順に足したエンジンでの chip_id
constexpr uint32_t kOpll = 1, kY8950 = 5, kOpl2 = 7, kOpl2ex = 11, kOpllex = 12;

void testChipList() {
    Engine e;
    const uint32_t n = A.Inquiry(e.h);
    bool order = (n == kChipCount);
    for (uint32_t i = 0; order && i < n; ++i)
        order = std::strcmp(A.GetSupportedChip(e.h, i), kChips[i]) == 0;
    check("chip list keeps the old order and appends OPL2EX ... KEYCLICK, OPLL2", order);

    // SSGS は利用側で YMZ705 の名前で、レジスタ配置が SSGEX と違う。受け付けると
    // 利用側は YMZ705 の配置で書き込む
    uint32_t ssgs = 0;
    check("AddChip does not take SSGS, which names the YMZ705",
          A.AddChip(e.h, "SSGS", kSsgClock, &ssgs) == FM_ERR_UNKNOWN_CHIP);

    bool rejected = true;
    for (const char* name : kChips) {
        uint32_t id = 0;
        rejected = rejected && A.AddChip(e.h, name, 0, &id) == FM_ERR_INVALID_ARG;
    }
    check("AddChip rejects clock 0 for every chip and adds nothing",
          rejected && A.GetChipName(e.h, 0) == nullptr);

    uint32_t opl2ex = e.add("OPL2EX");
    uint32_t opllex = e.add("OPLLEX");
    check("GetChipName returns the added names",
          std::strcmp(A.GetChipName(e.h, opl2ex), "OPL2EX") == 0 &&
          std::strcmp(A.GetChipName(e.h, opllex), "OPLLEX") == 0);
}

using Names = std::vector<std::string>;

// 仕様は並びを定めていないので、並べ替えて比べる
template <typename Count, typename Name>
Names listNames(Count count, Name name, Engine& e, uint32_t id) {
    Names names;
    const uint32_t n = count(e.h, id);
    for (uint32_t i = 0; i < n; ++i) {
        const char* s = name(e.h, id, i);
        names.push_back(s ? s : "(null)");
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool isOneOf(const char* name, std::initializer_list<const char*> set) {
    for (const char* s : set) if (!std::strcmp(name, s)) return true;
    return false;
}

void testPartApi() {
    Engine e;
    bool lists = true;
    for (const char* name : kChips) {
        uint32_t id = e.add(name);
        const Names expected = isOneOf(name, { "OPLL", "OPLLP", "OPLLX", "VRC7", "OPLL2" })
                             ? Names{ "MELODY", "RHYTHM" } : Names{};
        const Names parts = listNames(A.GetPartCount, A.GetPartName, e, id);
        if (parts != expected || listNames(A.GetPartCount, A.GetPartName, e, id) != parts) {
            std::printf("  %s has %u parts\n", name, A.GetPartCount(e.h, id));
            lists = false;
        }
    }
    check("parts: MELODY and RHYTHM for the OPLL family, none elsewhere", lists);
    check("GetPartCount is 0 and GetPartName is null for an unknown chip_id",
          A.GetPartCount(e.h, 1000) == 0 && A.GetPartName(e.h, 1000, 0) == nullptr);
    check("GetPartName is null past the last part",
          A.GetPartName(e.h, kOpll, 2) == nullptr && A.GetPartName(e.h, kOpl2, 0) == nullptr);

    float l = -1, r = -1;
    check("MELODY gain defaults to 1.0",
          A.GetPartGain(e.h, kOpll, "MELODY", &l, &r) == FM_OK && l == 1.0f && r == 1.0f);
    check("RHYTHM gain defaults to 1.0",
          A.GetPartGain(e.h, kOpll, "RHYTHM", &l, &r) == FM_OK && l == 1.0f && r == 1.0f);

    auto rejected = [&](uint32_t id, const char* part) {
        return A.SetPartGain(e.h, id, part, 0.5f, 0.5f) == FM_ERR_INVALID_ARG &&
               A.GetPartGain(e.h, id, part, &l, &r) == FM_ERR_INVALID_ARG;
    };
    check("part gain rejects a part the chip does not have",
          rejected(kOpll, "SSG") && rejected(kOpl2, "MELODY") && rejected(kOpllex, "MELODY"));
    check("part gain matches the whole name, case sensitively",
          rejected(kOpll, "melody") && rejected(kOpll, "MEL") && rejected(kOpll, "MELODYX") &&
          rejected(kOpll, ""));
    check("part gain rejects a null name and an unknown chip_id",
          rejected(kOpll, nullptr) && rejected(1000, "MELODY"));
    check("  (the rejected calls changed nothing)",
          A.GetPartGain(e.h, kOpll, "MELODY", &l, &r) == FM_OK && l == 1.0f && r == 1.0f &&
          A.GetPartGain(e.h, kOpll, "RHYTHM", &l, &r) == FM_OK && l == 1.0f && r == 1.0f);
    check("SetPartGain then GetPartGain returns the values",
          A.SetPartGain(e.h, kOpll, "RHYTHM", 0.25f, 0.75f) == FM_OK &&
          A.GetPartGain(e.h, kOpll, "RHYTHM", &l, &r) == FM_OK && l == 0.25f && r == 0.75f &&
          A.GetPartGain(e.h, kOpll, "MELODY", &l, &r) == FM_OK && l == 1.0f && r == 1.0f);
}

void testOpllParts() {
    const Regs regs = concat({ opllNote(0, 1), opllRhythm() });
    auto withGains = [&](float ml, float mr, float rl, float rr) {
        return play("OPLL", [&](Engine& e, uint32_t id) {
            A.SetPartGain(e.h, id, "MELODY", ml, mr);
            A.SetPartGain(e.h, id, "RHYTHM", rl, rr);
            e.write(id, regs);
        });
    };
    Out both    = withGains(1, 1, 1, 1);
    Out melody  = withGains(1, 1, 0, 0);
    Out rhythm  = withGains(0, 0, 1, 1);
    // 片方の部位を 0 にした出力は、もう片方だけを鳴らしたチップの出力と一致する
    Out melodyChip = play("OPLL", opllNote(0, 1));
    Out rhythmChip = play("OPLL", opllRhythm());
    check("OPLL: melody gain alone gives exactly the melody",
          audible(melody) && same(melody, melodyChip));
    check("OPLL: rhythm gain alone gives exactly the rhythm",
          audible(rhythm) && same(rhythm, rhythmChip));
    double d = 0.0;
    for (size_t i = 0; i < both.l.size(); ++i)
        d = std::fmax(d, std::fabs((double)both.l[i] - ((double)melodyChip.l[i] + rhythmChip.l[i])));
    check("OPLL: with default gains the output is melody + rhythm", d < 1e-6);

    Out leftOnlyRhythm = withGains(1, 1, 1, 0);
    check("OPLL: part gains act on L and R separately",
          leftOnlyRhythm.l == both.l && leftOnlyRhythm.r == melody.r);
}

// YM2413 の書き込みの列を、同じ音になる YM2420 の書き込みの列に直す。
//   YM2413: 1xh = F-Number b7-0                 2xh = SUS(b5) KEY(b4) BLOCK(b3-1) F-Number b8(b0)
//   YM2420: 1xh = BLOCK(b7-5) F-Number b8-4     2xh = SUS(b5) KEY(b4) F-Number b3-0
// ビットが 2 つのレジスタの間で移るので、どちらの書き込みも 2 つの書き込みにする
Regs toOpll2(const Regs& opll) {
    uint8_t lo[9] = {}, hi[9] = {};
    Regs r;
    for (const Reg& w : opll) {
        const int ch = w.reg & 0x0F, bank = w.reg & 0xF0;
        if ((bank != 0x10 && bank != 0x20) || ch > 8) { r.push_back(w); continue; }
        (bank == 0x10 ? lo : hi)[ch] = w.val;
        const int fnum = ((hi[ch] & 1) << 8) | lo[ch], block = (hi[ch] >> 1) & 7;
        r.push_back({ (uint8_t)(0x10 + ch), (uint8_t)((block << 5) | (fnum >> 4)) });
        r.push_back({ (uint8_t)(0x20 + ch), (uint8_t)((hi[ch] & 0x30) | (fnum & 0x0F)) });
    }
    return r;
}

// YM2420 は F-Number と BLOCK のレジスタの配置だけが YM2413 と違う
void testOpll2() {
    // F-Number 122h、BLOCK 4 (A4)。toOpll2 を通さず、レジスタの表から手で置いた値
    const Regs voice = { { 0x30, 0x30 } };
    const Regs a4Opll  = { { 0x10, 0x22 }, { 0x20, 0x19 } };
    const Regs a4Opll2 = { { 0x10, 0x92 }, { 0x20, 0x12 } };
    Out a4 = play("OPLL", concat({ voice, a4Opll }));
    check("OPLL2: 10h = 92h, 20h = 12h is the OPLL's 22h, 19h (F-Number 122h, BLOCK 4)",
          audible(a4) && same(play("OPLL2", concat({ voice, a4Opll2 })), a4));
    check("OPLL2: the YM2413 layout gives another pitch",
          maxDiff(play("OPLL2", concat({ voice, a4Opll })).l, a4.l) > kSilent);

    bool notes = true;
    for (int block = 0; block < 8; ++block) {
        for (int fnum : { 0x0AA, 0x155, 0x10F, 0x1F0 }) {
            const int ch = (block + fnum) % 9;
            const Regs regs = {
                { (uint8_t)(0x30 + ch), 0x30 },
                { (uint8_t)(0x10 + ch), (uint8_t)(fnum & 0xFF) },
                { (uint8_t)(0x20 + ch), (uint8_t)(0x10 | (block << 1) | (fnum >> 8)) },
            };
            Out o = play("OPLL", regs);
            notes = notes && audible(o) && same(play("OPLL2", toOpll2(regs)), o);
        }
    }
    check("OPLL2: every BLOCK, with each F-Number bit on and off, matches the OPLL", notes);

    bool voices = true;
    for (int v = 1; v < 16; ++v) {
        Out o = play("OPLL", opllNote(0, v));
        voices = voices && audible(o) && same(play("OPLL2", toOpll2(opllNote(0, v))), o);
    }
    check("OPLL2: the 15 preset voices are the OPLL's", voices);
    const Regs user = concat({ opllUserVoice(), opllNote(0, 0) });
    Out userOpll = play("OPLL", user);
    check("OPLL2: the user voice sounds as on the OPLL",
          audible(userOpll) && same(play("OPLL2", toOpll2(user)), userOpll));

    // 鳴っている音に、片方のレジスタだけを書く
    auto then = [&](const char* chip, const Regs& note, const Regs& change) {
        return play(chip, [&](Engine& e, uint32_t id) {
            e.write(id, concat({ voice, note }));
            e.render(480);
            e.write(id, change);
        });
    };
    check("OPLL2: 10h alone moves BLOCK and F-Number b8-4 of a sounding note",
          same(then("OPLL2", a4Opll2, { { 0x10, 0xB5 } }),                      // 152h、BLOCK 5
               then("OPLL", a4Opll, { { 0x10, 0x52 }, { 0x20, 0x1B } })));
    check("OPLL2: 20h alone moves F-Number b3-0 and leaves BLOCK",
          same(then("OPLL2", a4Opll2, { { 0x20, 0x1F } }),                      // 12Fh、BLOCK 4
               then("OPLL", a4Opll, { { 0x10, 0x2F }, { 0x20, 0x19 } })));
    Out released  = then("OPLL", a4Opll, { { 0x20, 0x09 } });
    Out sustained = then("OPLL", a4Opll, { { 0x20, 0x29 } });
    check("OPLL2: SUS and KEY are b5 and b4 of 20h, as on the OPLL",
          maxDiff(sustained.l, released.l) > kSilent &&
          same(then("OPLL2", a4Opll2, { { 0x20, 0x02 } }), released) &&
          same(then("OPLL2", a4Opll2, { { 0x20, 0x22 } }), sustained));

    // 部位ごとに L と R で違うゲインを掛け、メロディとリズムの取り違えが見えるようにする
    const Regs mix = concat({ opllNote(0, 1), opllRhythm() });
    auto parted = [](const char* chip, const Regs& regs) {
        return play(chip, [&](Engine& e, uint32_t id) {
            A.SetPartGain(e.h, id, "MELODY", 1.0f, 0.25f);
            A.SetPartGain(e.h, id, "RHYTHM", 0.5f, 1.0f);
            e.write(id, regs);
        });
    };
    Out mixed = play("OPLL", mix), partedOpll = parted("OPLL", mix);
    check("OPLL2: melody and rhythm together sound as on the OPLL",
          audible(mixed) && same(play("OPLL2", toOpll2(mix)), mixed));
    check("OPLL2: the part gains act as on the OPLL",
          !same(partedOpll, mixed) && same(parted("OPLL2", toOpll2(mix)), partedOpll));
}

void testOpllex() {
    // バンクごとに音色 1 を鳴らす
    Out bank[4];
    for (int b = 0; b < 4; ++b)
        bank[b] = play("OPLLEX", concat({ { { 0x40, (uint8_t)b } }, opllNote(0, 1) }));
    bool allAudible = true, allDiffer = true;
    for (int b = 0; b < 4; ++b) {
        allAudible = allAudible && audible(bank[b]);
        for (int c = b + 1; c < 4; ++c)
            allDiffer = allDiffer && maxDiff(bank[b].l, bank[c].l) > kSilent;
    }
    check("OPLLEX: voice 1 sounds in every bank", allAudible);
    check("OPLLEX: voice 1 sounds different in each of the four banks", allDiffer);

    check("OPLLEX: bits above b1:b0 of the bank register are ignored",
          same(play("OPLLEX", concat({ { { 0x40, 0xFD } }, opllNote(0, 1) })), bank[1]));

    // ch0 にバンク 1、ch1 にバンク 2 を同時に持たせる。チャンネルの出力は
    // 足し合わされるだけなので、別々に鳴らした和と (丸めの範囲で) 一致する
    Out ch0 = play("OPLLEX", concat({ { { 0x40, 1 } }, opllNote(0, 1) }));
    Out ch1 = play("OPLLEX", concat({ { { 0x41, 2 } }, opllNote(1, 1) }));
    Out both = play("OPLLEX", concat({ { { 0x40, 1 }, { 0x41, 2 } }, opllNote(0, 1), opllNote(1, 1) }));
    Out lastWins = play("OPLLEX", concat({ { { 0x40, 2 }, { 0x41, 2 } }, opllNote(0, 1), opllNote(1, 1) }));
    double d = 0.0;
    for (size_t i = 0; i < both.l.size(); ++i)
        d = std::fmax(d, std::fabs((double)both.l[i] - ((double)ch0.l[i] + ch1.l[i])));
    check("OPLLEX: two channels hold different banks at the same time",
          d < 4.0 / 32768 && maxDiff(both.l, lastWins.l) > kSilent);

    Out playing = play("OPLLEX", [](Engine& e, uint32_t id) {
        e.write(id, opllNote(0, 1));
        e.render(100);
        e.write(id, { { 0x40, 3 } });
    });
    Out untouched = play("OPLLEX", [](Engine& e, uint32_t id) {
        e.write(id, opllNote(0, 1));
        e.render(100);
    });
    check("OPLLEX: writing the bank register re-points a channel already playing",
          maxDiff(playing.l, untouched.l) > kSilent);

    // ユーザー音色はバンクに属さない。素の OPLL との突き合わせは testOpllexPan
    Out user0 = play("OPLLEX", concat({ opllUserVoice(), { { 0x40, 0 } }, opllNote(0, 0) }));
    Out user3 = play("OPLLEX", concat({ opllUserVoice(), { { 0x40, 3 } }, opllNote(0, 0) }));
    check("OPLLEX: the user voice does not change with the bank", audible(user0) && same(user0, user3));

    Regs junk;
    for (int r = 0x49; r < 0x50; ++r) junk.push_back({ (uint8_t)r, 0xFF });
    for (int r = 0x59; r < 0x100; ++r) junk.push_back({ (uint8_t)r, 0xFF });
    check("OPLLEX: registers 49h-4Fh and past 58h change nothing",
          same(play("OPLLEX", concat({ junk, { { 0x40, 1 } }, opllNote(0, 1) })), bank[1]));
}

// Y8960 の 8bit の定位 (1 が左端、128 が中央、255 が右端) を等パワーの則で
// 振ったときの、右と左の比
double panTan(uint8_t pan) {
    return std::tan((pan - 1) / 254.0 * 1.57079632679489661923);
}

// 中央の倍率 cos(pi/4)
constexpr double kCentreGain = 0.70710678118654752;

Regs opllexPan(int ch, uint8_t pan) {
    return { { (uint8_t)(0x50 + ch), pan } };
}

// リズムモードで keys (0Eh の下位 5 ビット) の音だけを鳴らす
Regs opllRhythmKeys(uint8_t keys) {
    Regs r = opllRhythm();
    r.back().val = (uint8_t)(0x20 | keys);
    return r;
}

void testOpllexPan() {
    const Regs note = concat({ opllUserVoice(), opllNote(0, 0) });
    Out center = play("OPLLEX", note);
    auto panned = [&](uint8_t pan) { return play("OPLLEX", concat({ opllexPan(0, pan), note })); };
    Out left = panned(1), right = panned(255);
    check("OPLLEX: a channel sounds on both sides alike until 50h-58h are written",
          audible(center) && center.l == center.r);
    check("OPLLEX: pan 128 is the centre, and the undefined 0 is hard left like 1",
          same(panned(128), center) && same(panned(0), left) && !same(left, center));
    // 左端の倍率はちょうど 1 なので、素の OPLL の出力そのものになる。
    // 素の OPLL はコアが L と R を同じ位相で取るので、レート変換の位相もここで見ている
    Out opll = play("OPLL", note);
    check("OPLLEX: pan 1 is hard left, exactly the plain OPLL's output",
          left.l == opll.l && allZero(left.r));
    check("OPLLEX: pan 255 is hard right", right.r == left.l && allZero(right.l));
    check("OPLLEX: the centre is equal power (cos 45 degrees each side)",
          std::fabs(rms(center.l) / rms(left.l) - kCentreGain) < 0.01);
    Out p64 = panned(64);
    check("OPLLEX: pan 64 leans left by the equal power law",
          std::fabs(rms(p64.r) / rms(p64.l) - panTan(64)) < 0.01 &&
          std::fabs((rms(p64.l) * rms(p64.l) + rms(p64.r) * rms(p64.r)) /
                    (rms(left.l) * rms(left.l)) - 1.0) < 0.02);

    Out ch0Left  = play("OPLLEX", concat({ opllexPan(0, 1), opllNote(0, 1) }));
    Out ch1Right = play("OPLLEX", concat({ opllexPan(1, 255), opllNote(1, 2) }));
    Out apart    = play("OPLLEX", concat({ opllexPan(0, 1), opllexPan(1, 255),
                                          opllNote(0, 1), opllNote(1, 2) }));
    check("OPLLEX: each channel has its own position",
          apart.l == ch0Left.l && apart.r == ch1Right.r);

    // リズムの音は、使うスロットのチャンネルの定位に従う
    struct Drums { int ch; uint8_t keys; const char* what; };
    const Drums drums[] = {
        { 6, 0x10, "56h places BD" },
        { 7, 0x09, "57h places HH and SD" },
        { 8, 0x06, "58h places TOM and CYM" },
    };
    for (const Drums& d : drums) {
        Regs pans;
        for (int ch = 6; ch < 9; ++ch)
            pans.push_back({ (uint8_t)(0x50 + ch), (uint8_t)(ch == d.ch ? 1 : 255) });
        // 打つ音は揃える。HH と CYM の波は、もう片方を打ったかどうかで変わる
        Out here = play("OPLLEX", concat({ pans, opllRhythmKeys(d.keys) }));
        Out only = play("OPLLEX", concat({ opllexPan(6, 1), opllexPan(7, 1), opllexPan(8, 1),
                                           opllRhythmKeys(d.keys) }));
        // 左端の倍率 1 は定位を持たない音の倍率と同じなので、R が 0 であることも見る
        check(std::string("OPLLEX: ") + d.what,
              rms(only.l) > kSilent && allZero(only.r) && same(here, only));
    }
}

// YM2413 のユーザー音色 (00h-07h)
Regs opllVoice(const uint8_t (&v)[8]) {
    Regs r;
    for (uint8_t i = 0; i < 8; ++i) r.push_back({ i, v[i] });
    return r;
}

// SL の高さにいる間は減衰の段を足さない (Y8960 の RTL (IKAOPLL)、emu2413 v1.7.1)。段を足すと、
// 減衰に入った直後の 1 回だけ DR の段が入り、SL = 0 でも DR = 15 なら 2 段下がる。
// DR が効いていることの対照は SL = 3 で取る
void testOpllexSustainLevel() {
    for (const char* chip : { "OPLLEX", "OPLL" }) {
        const std::string name = chip;
        // キャリアだけ: モジュレータは TL = 63。キャリアは EGT = 1、AR = 15、RR = 15
        auto carrier = [chip](uint8_t dr, uint8_t sl) {
            const uint8_t v[8] = { 0x21, 0x21, 0x3F, 0x00, 0xFF, (uint8_t)(0xF0 | dr), 0x0F,
                                   (uint8_t)((sl << 4) | 0x0F) };
            return play(chip, concat({ opllVoice(v), opllNote(0, 0) }));
        };
        // モジュレータを効かせ、キャリアは減衰しない形にする
        auto modulator = [chip](uint8_t dr) {
            const uint8_t v[8] = { 0x21, 0x21, 0x10, 0x00, (uint8_t)(0xF0 | dr), 0xF0, 0x0F, 0x0F };
            return play(chip, concat({ opllVoice(v), opllNote(0, 0) }));
        };
        Out c0 = carrier(0, 0);
        check(name + ": SL = 0 keeps the carrier at its peak whatever DR is",
              audible(c0) && same(carrier(15, 0), c0));
        Out m0 = modulator(0);
        check(name + ": SL = 0 keeps the modulator at its peak whatever DR is",
              audible(m0) && same(modulator(15), m0));
        check(name + ": with SL = 3, DR still decays the carrier",
              maxDiff(carrier(15, 3).l, carrier(0, 3).l) > kSilent);
    }
}

// 1 出力サンプルをチップの 1 サンプルにするクロック。レート変換を通らないので、
// サンプルごとの値を期待値と比べられる
constexpr uint32_t kOpllDirect = 72 * kRate;

struct OpllexDirect : Engine {
    uint32_t id;
    OpllexDirect() : id(add("OPLLEX", kOpllDirect)) {}
    void put(const Regs& regs) { write(id, regs); }
};

void append(Out& to, const Out& o) {
    to.l.insert(to.l.end(), o.l.begin(), o.l.end());
    to.r.insert(to.r.end(), o.r.begin(), o.r.end());
}

// キャリアだけが鳴る音色。モジュレータは TL = 63 でもわずかに残るので、AR = 0 で立ち上がらせない。
// flags はキャリアの 01h (AM、VIB、EGT、KSR、ML)
Regs opllCarrier(uint8_t flags, uint8_t ardr = 0xF0, uint8_t slrr = 0x0F) {
    const uint8_t v[8] = { 0x21, flags, 0x3F, 0x00, 0x00, ardr, 0x0F, slrr };
    return opllVoice(v);
}

Regs opllFreq(int fnum, int block, bool key) {
    return { { 0x10, (uint8_t)(fnum & 0xFF) },
             { 0x20, (uint8_t)((key ? 0x10 : 0) | (block << 1) | (fnum >> 8)) } };
}

// Y8960 の RTL (IKAOPLL) は、F ナンバーの 2 倍に揺れを足した値をブロックでずらし、最下位の
// 桁を落としてから倍率を掛ける。ブロック 0 では揺れの奇数の段がこの桁に入るので、鳴る音は
// 「(2F + 揺れ) / 2 の切り捨て」を F ナンバーに書いた音と同じになる
struct VibratoSteps { int fnum[8]; };
const VibratoSteps kVibrato460 = { { 460, 461, 463, 461, 460, 458, 456, 458 } };
const VibratoSteps kVibrato64  = { { 64, 64, 64, 64, 64, 64, 63, 64 } };

void testOpllexVibrato() {
    // 揺れの段は 1024 サンプルごとに進む。最初の段はリセットからなので 1 つ短い
    auto stepped = [](const VibratoSteps& v) {
        OpllexDirect e;
        e.put(concat({ opllCarrier(0x2F), { { 0x30, 0x00 } }, opllFreq(v.fnum[0], 0, true) }));
        Out o;
        for (int s = 0; s < 8; ++s) {
            e.put(opllFreq(v.fnum[s], 0, true));
            append(o, e.render(s == 0 ? 1023 : 1024));
        }
        return o;
    };
    auto steady = [](uint8_t flags, int fnum) {
        OpllexDirect e;
        e.put(concat({ opllCarrier(flags), { { 0x30, 0x00 } }, opllFreq(fnum, 0, true) }));
        return e.render(8 * 1024 - 1);
    };
    for (const VibratoSteps* v : { &kVibrato460, &kVibrato64 }) {
        Out vib = steady(0x6F, v->fnum[0]);
        check("OPLLEX: vibrato in block 0 loses the odd bit before the multiplier (F = " +
                  std::to_string(v->fnum[0]) + ")",
              audible(vib) && same(vib, stepped(*v)) && !same(vib, steady(0x2F, v->fnum[0])));
    }
}

// 減衰の無い OPLLEX の 1 音が、左端か右端の定位で、この位相 (1 周が 400h) の正弦の高さにあるか
bool opllAtPhase(float v, int phase) {
    return std::fabs(v - 4084.0 / 32768 * std::sin((phase + 0.5) * 3.14159265358979 / 512)) < 8.0 / 32768;
}

// 数字の列 want が v の中で始まる位置 (0-39)。at は、値がその数字に当たるか。最後まで合う所が無ければ -1
int follows(const char* want, const std::vector<float>& v, const std::function<bool(float, int)>& at) {
    const int n = (int)std::strlen(want);
    for (int from = 0; from < 40; ++from) {
        int i = 0;
        while (i < n && at(v[from + i], want[i] - '0')) ++i;
        if (i == n) return from;
    }
    return -1;
}

// HH と CYM の波。どちらも打つと位相が頭に戻り、波は 2 つの位相の桁を混ぜて決まる。HH に入る
// CYM の位相と、HH の位相の下の桁は、1 サンプル前のもの。期待値は Y8960 の RTL (IKAOPLL) を
// 走らせて得た列で、打った 20 サンプル後から 128 サンプル
void testOpllexHat() {
    struct Steps { Regs freq; const char* hh; const char* cym; };
    const Steps steps[] = {
        { { { 0x17, 0x50 }, { 0x27, 0x05 }, { 0x18, 0xC0 }, { 0x28, 0x01 } },
          "3331233333333333333333333023333312333333333310233310210233310233"
          "3333333102331023333333333333333333023331023333333333323333123310",
          "1111011111111111111111111001111110111111111110011110010011110011"
          "1111111100111001111111111111111111001111001111111111101111101110" },
        { { { 0x17, 0x3B }, { 0x27, 0x07 }, { 0x18, 0xC7 }, { 0x28, 0x06 } },
          "3123312333333123332313333323333333313333323333312333333123312333"
          "3331233333312333333333333133333231331232313331233333313331233333",
          "1101110111111101110111111101111111111111101111110111111101110111"
          "1111011111110111111111111111111011111010111111011111111111011111" },
    };
    // 列の 0-3 が指す HH の位相。1 つ目はノイズが 1 のとき、2 つ目は 0 のとき
    const int hhPhase[4][2] = { { 0x0D0, 0x034 }, { 0x0F4, 0x010 }, { 0x210, 0x2F4 }, { 0x234, 0x2D0 } };
    const int cymPhase[2] = { 0x100, 0x300 };

    auto hit = [](const Steps& s, uint8_t test) {
        OpllexDirect e;
        // HH を左、CYM を右に分ける
        e.put(concat({ { { 0x0F, test }, { 0x37, 0x00 }, { 0x38, 0x00 }, { 0x57, 1 }, { 0x58, 255 } },
                       s.freq, { { 0x0E, 0x20 } } }));
        e.render(100);
        e.put({ { 0x0E, 0x23 } });
        return e.render(256);
    };
    bool held = true, moving = true, cym = true;
    for (const Steps& s : steps) {
        Out one = hit(s, 0x03), noisy = hit(s, 0x01);
        const int at = follows(s.hh, one.l, [&](float v, int c) { return opllAtPhase(v, hhPhase[c][0]); });
        held = held && at >= 0;
        moving = moving && !same(one, noisy) && follows(s.hh, noisy.l, [&](float v, int c) {
            return opllAtPhase(v, hhPhase[c][0]) || opllAtPhase(v, hhPhase[c][1]);
        }) >= 0;
        const int cymAt = follows(s.cym, one.r, [&](float v, int c) { return opllAtPhase(v, cymPhase[c]); });
        // CYM は RTL の最後のスロットで、波が出るのは次のサンプルに入ってから。その分、列の頭は 1 つ早い
        cym = cym && cymAt >= 0 && (at < 0 || cymAt == at - 1);
    }
    check("OPLLEX: HH goes through the RTL's phases from the key on, noise = 1", held);
    check("OPLLEX: HH goes through the RTL's phases from the key on, with the noise running", moving);
    check("OPLLEX: CYM goes through the RTL's phases from the key on", cym);
}

// SD の波。SD 自身の位相でなく HH の位相を使うので、SD だけを打っても位相は頭に戻らず、鳴っている間に
// HH を打つと位相が飛ぶ。期待値は Y8960 の RTL (IKAOPLL) を走らせて得た列で、0 が 100h、1 が 200h。
// 最後に打った 20 サンプル後から 128 サンプル
void testOpllexSnare() {
    struct Steps { Regs freq; const char* alone; const char* jump; };
    const Steps steps[] = {
        { { { 0x17, 0x50 }, { 0x27, 0x05 } },
          "0000000000000000000000000000011111111111111111111111111111111111"
          "1111111111111111111111111111111111111111111111111111111111111110",
          "0000000000000000000000000000000000000000000000000000000000000000"
          "0000000000000111111111111111111111111111111111111111111111111111" },
        { { { 0x17, 0x3B }, { 0x27, 0x07 } },
          "1111111111111111111111111111111111111111111111111000000000000000"
          "0000000000000000000000000000000000000111111111111111111111111111",
          "0000000000000000000000000000000011111111111111111111111111111111"
          "1111111111111111111100000000000000000000000000000000000000000000" },
    };
    bool alone = true, jump = true;
    for (const Steps& s : steps) {
        // ノイズを止め、HH は音量 15 で邪魔にならない大きさにする。RTL では 1 回の書き込みに 3 サンプルかかる
        auto start = [&](OpllexDirect& e) {
            e.put(concat({ { { 0x0F, 0x02 }, { 0x37, 0xF0 }, { 0x57, 1 } }, s.freq, { { 0x0E, 0x20 } } }));
            e.render(103);
        };
        auto key = [](OpllexDirect& e, uint8_t keys, uint32_t samples) {
            e.put({ { 0x0E, (uint8_t)(0x20 | keys) } });
            return e.render(3 + samples);
        };
        // 打ってからの時間も RTL と合うこと。RTL の書き込みにかかる時間は、波が出るまでの遅れと打ち消し合う
        auto onTime = [](const char* want, const Out& o) {
            return follows(want, o.l, [](float v, int c) {
                return c == 0 ? v > 2000.0f / 32768 : std::fabs(v) < 100.0f / 32768;
            }) == 20;
        };
        OpllexDirect a, b;
        start(a);
        key(a, 0x01, 200);
        key(a, 0x00, 37);
        alone = alone && onTime(s.alone, key(a, 0x08, 200));
        start(b);
        key(b, 0x08, 75);
        jump = jump && onTime(s.jump, key(b, 0x09, 200));
    }
    check("OPLLEX: SD hit alone goes on with the phase of HH, as in the RTL", alone);
    check("OPLLEX: hitting HH starts the phase of a sounding SD over, as in the RTL", jump);
}

// テストレジスタ (0Fh) の bit0・1・3。どれも Y8960 の RTL (IKAOPLL) を走らせて得た振る舞い
void testOpllexTestRegister() {
    // --- bit0: 減衰の和 (EG、TL、AM) を 0 にする。EG は裏で進み続ける
    {
        auto loud = [](uint8_t test) {
            OpllexDirect e;
            const uint8_t v[8] = { 0x21, 0xA1, 0x3F, 0x00, 0xF0, 0xF0, 0x0F, 0x0F };
            e.put(concat({ { { 0x0F, test } }, opllVoice(v), { { 0x30, 0x0F } }, opllFreq(256, 4, true) }));
            return e.render();
        };
        OpllexDirect full;
        const uint8_t v[8] = { 0x21, 0x21, 0x00, 0x00, 0xF0, 0xF0, 0x0F, 0x0F };  // 両方の TL = 0
        full.put(concat({ opllVoice(v), { { 0x30, 0x00 } }, opllFreq(256, 4, true) }));
        Out reference = full.render();
        check("OPLLEX: 0Fh bit 0 takes TL, the volume and AM out of a sounding channel",
              audible(reference) && same(loud(0x01), reference) && !same(loud(0x00), reference));
    }
    {
        OpllexDirect e;
        e.put(concat({ { { 0x0F, 0x01 } }, opllCarrier(0x21), { { 0x30, 0x00 } }, opllFreq(256, 4, false) }));
        check("OPLLEX: 0Fh bit 0 leaves a channel silent until it is keyed", allEqual(e.render(), 0.0));
    }
    {
        auto after = [](uint8_t test) {
            OpllexDirect e;
            // DR = 4、SL = 15 で、止めずに減衰させておく
            e.put(concat({ opllCarrier(0x21, 0xF4, 0xFF), { { 0x30, 0x00 }, { 0x0F, test } }, opllFreq(256, 4, true) }));
            Out first = e.render(2000);
            e.put({ { 0x0F, 0x00 } });
            Out rest = e.render(2000);
            return std::make_pair(first, rest);
        };
        auto with = after(0x01), without = after(0x00);
        check("OPLLEX: the envelope goes on under 0Fh bit 0",
              audible(with.second) && !same(with.first, without.first) && same(with.second, without.second));
    }

    // --- bit1: LFO を初めに戻したまま止め、ノイズの出力を 1 にする
    {
        auto note = [](uint8_t test, uint8_t flags) {
            OpllexDirect e;
            e.put(concat({ { { 0x0F, test } }, opllCarrier(flags), { { 0x30, 0x00 } }, opllFreq(460, 3, true) }));
            return e.render(8192);
        };
        Out still = note(0x00, 0x21);
        check("OPLLEX: 0Fh bit 1 holds AM and vibrato at 0",
              audible(still) && same(note(0x02, 0xE1), still) && !same(note(0x00, 0xE1), still));
    }
    {
        // SD は、自分の位相の 1 桁とノイズから作る。ノイズが動かなければ、位相の周期 (F = 256、
        // ブロック 4 で 128 サンプル) を繰り返す。bit0 も立てて、減衰で形が変わらないようにする
        auto repeats = [](uint8_t test, uint8_t then) {
            OpllexDirect e;
            e.put(concat({ { { 0x0F, test }, { 0x17, 0x00 }, { 0x27, 0x09 }, { 0x37, 0x00 } },
                           { { 0x0E, 0x20 }, { 0x0E, 0x28 } } }));
            e.render(1024);
            e.put({ { 0x0F, then } });
            Out o = e.render(1024);
            bool all = audible(o);
            for (size_t i = 256; i + 128 < o.l.size(); ++i) all = all && o.l[i] == o.l[i + 128];
            return all;
        };
        check("OPLLEX: 0Fh bit 1 stops the noise", repeats(0x03, 0x03) && !repeats(0x01, 0x01));
        check("OPLLEX: the noise runs again once 0Fh bit 1 is cleared", !repeats(0x03, 0x01));
    }
    {
        // ノイズの 0 と 1 のどちらに固まるかは、SD が通る位相で分かる (HH は testOpllexHat で見る)。
        // RTL の式で 1 を入れると 100h と 200h
        auto holds = [](uint8_t key, int phase1, int phase2) {
            OpllexDirect e;
            e.put({ { 0x0F, 0x03 }, { 0x17, 0x00 }, { 0x27, 0x09 }, { 0x37, 0x00 }, { 0x57, 0x01 },
                    { 0x18, 0x00 }, { 0x28, 0x09 }, { 0x0E, 0x20 }, { 0x0E, key } });
            e.render(256);
            Out o = e.render(1024);
            auto count = [&](int phase) {
                return std::count_if(o.l.begin(), o.l.end(), [&](float v) { return opllAtPhase(v, phase); });
            };
            const auto n1 = count(phase1), n2 = count(phase2);
            return n1 > 0 && n2 > 0 && n1 + n2 == (std::ptrdiff_t)o.l.size();
        };
        check("OPLLEX: 0Fh bit 1 holds SD at the phases that the RTL's noise = 1 selects",
              holds(0x28, 0x100, 0x200));
    }

    // --- bit3: LFO を毎サンプル進め、EG の分周の上の桁を、最後に書いた値の D2 で埋める
    {
        // 山の位相で F ナンバーを 0 にすると、出力は減衰だけで決まる一定の値になる。
        // AM の値 (0.375 dB 単位) は、AM の無い音との比から読む
        auto amValues = [](uint32_t before) {
            auto run = [&](uint8_t flags) {
                OpllexDirect e;
                e.put(concat({ opllCarrier(flags), { { 0x30, 0x00 } }, opllFreq(256, 4, true) }));
                e.render(33);
                e.put(concat({ opllFreq(0, 4, true), { { 0x0F, 0x02 }, { 0x0F, 0x00 } } }));
                e.render(before);
                e.put({ { 0x0F, 0x08 } });
                return e.render(256);
            };
            Out with = run(0xA1), without = run(0x21);
            std::vector<int> am;
            for (size_t i = 0; i < with.l.size(); ++i)
                am.push_back((int)std::lround(20.0 * std::log10((double)without.l[i] / with.l[i]) / 0.375));
            return am;
        };
        std::vector<int> up, down;
        for (int i = 0; i < 256; ++i) {
            up.push_back(((1 + i) & 127) >> 3);
            down.push_back(((54 - i) & 127) >> 3);
        }
        // LFO を戻してから bit3 を立てるまでのサンプル数。3 は上がり始め、9920 は 55 まで下がった所
        check("OPLLEX: 0Fh bit 3 turns AM into a 128 sample sawtooth, rising while AM rises",
              amValues(3) == up);
        check("OPLLEX: 0Fh bit 3 turns AM into a 128 sample sawtooth, falling while AM falls",
              amValues(9920) == down);
    }
    {
        OpllexDirect vib, ref;
        vib.put(concat({ opllCarrier(0x6F), { { 0x30, 0x00 }, { 0x0F, 0x08 } }, opllFreq(460, 0, true) }));
        ref.put(concat({ opllCarrier(0x2F), { { 0x30, 0x00 }, { 0x0F, 0x08 } }, opllFreq(460, 0, true) }));
        Out want;
        for (int i = 0; i < 1000; ++i) {
            ref.put(opllFreq(kVibrato460.fnum[(i + 1) & 7], 0, true));
            append(want, ref.render(1));
        }
        check("OPLLEX: 0Fh bit 3 steps the vibrato every sample", same(vib.render(1000), want));
    }
    {
        // 速さ (0-63) は AR か DR の 4 倍にキースケールの分を足したもの。F ナンバーとブロックを
        // (128, 0) と (64, 1) にすると、音の高さは同じで、足される分だけが 0 と 2 に変わる。
        // 最後の書き込みは何も起きないレジスタ (08h) で、D2 だけを決める
        auto run = [](bool attack, int rate, uint8_t test, uint8_t last) {
            OpllexDirect e;
            const bool two = (rate & 3) == 2;
            const uint8_t r = (uint8_t)(rate >> 2);
            e.put(concat({ opllCarrier(0x3F, attack ? (uint8_t)(r << 4) : (uint8_t)(0xF0 | r), 0xFF),
                           { { 0x30, 0x00 }, { 0x0F, test } },
                           opllFreq(two ? 64 : 128, two ? 1 : 0, true), { { 0x08, last } } }));
            return e.render(1000);
        };
        for (bool attack : { false, true }) {
            const std::string what = attack ? "attack" : "decay";
            auto bit3 = [&](int rate, uint8_t last) { return run(attack, rate, 0x08, last); };
            // 進まない EG の音。アタックなら無音のまま、減衰なら頂点のまま
            Out held = run(attack, 0, 0x00, 0x00);
            check("OPLLEX: 0Fh bit 3 stops an " + std::string(attack ? "" : "envelope in ") + what + " below rate 44",
                  same(bit3(42, 0x00), held) && same(bit3(42, 0x04), held) &&
                  !same(run(attack, 42, 0x00, 0x00), held));
            check("OPLLEX: 0Fh bit 3 with D2 = 0 takes rates 50 and 54 to the next one, " + what,
                  same(bit3(50, 0x00), bit3(52, 0x00)) && same(bit3(54, 0x00), bit3(56, 0x00)) &&
                  !same(bit3(48, 0x00), bit3(52, 0x00)));
            check("OPLLEX: 0Fh bit 3 with D2 = 1 takes rates 50 and 54 to the one below, " + what,
                  same(bit3(50, 0x04), bit3(48, 0x04)) && same(bit3(54, 0x04), bit3(52, 0x04)) &&
                  !same(bit3(48, 0x04), bit3(52, 0x04)));
            check("OPLLEX: 0Fh bit 3 leaves rates 48 and 52 as they are, " + what,
                  same(bit3(48, 0x00), run(attack, 48, 0x00, 0x00)) && same(bit3(52, 0x04), run(attack, 52, 0x00, 0x00)));
            // 速さ 44-47 だけは、アタックと減衰、D2 の 0 と 1 で扱いが分かれる
            Out r46d0 = bit3(46, 0x00), r46d1 = bit3(46, 0x04);
            if (attack)
                check("OPLLEX: 0Fh bit 3 lets an attack at rate 46 go on with either D2, below rate 48",
                      audible(r46d0) && audible(r46d1) && rms(r46d0.l) < rms(bit3(48, 0x00).l) &&
                      rms(r46d1.l) < rms(bit3(48, 0x04).l));
            else
                check("OPLLEX: 0Fh bit 3 decays at rate 46 as at 48 with D2 = 1, and stops it with D2 = 0",
                      same(r46d1, bit3(48, 0x04)) && same(r46d0, held));
        }
    }
}

// レート変換器は補間位置を全チャンネルで共有している。calcStereo が L と R を同じ
// 位置で取っていなければ、中央定位のチップでも L と R が食い違う。
// OPLL 系は L と R にメロディとリズムを振り分けているので、この形では見られない。
// OPLLEX は、左端に置いた音が素の OPLL と一致することで見ている (testOpllexPan)
void testConverterPhase() {
    static const char* chips[] = { "Y8950", "OPL", "OPL2", "OPL2EX" };
    for (const char* chip : chips) {
        Out o = play(chip, oplNotes(true));
        check(std::string(chip) + ": L == R at 48 kHz (converter phase aligned)",
              audible(o) && o.l == o.r);
    }
}

// BDh を書く前に extra を差し込む。鍵を押す前に音色を変えるため
Regs beforeKeys(Regs notes, const Regs& extra) {
    notes.insert(notes.end() - 1, extra.begin(), extra.end());
    return notes;
}

// OPL2EX の FM は、Y8960 の RTL に合わせたところ (CY の位相、01h の扱い) のほかは
// 素の OPL2 と同じ
void testOpl2exFm() {
    constexpr uint8_t kNoCymbal = 0x1F & ~0x02;
    Out opl2   = play("OPL2",   oplNotes(true, true, kNoCymbal));
    Out opl2ex = play("OPL2EX", concat({ opl2exHardLeft(), oplNotes(true, true, kNoCymbal) }));
    Out plain  = play("OPL2",   oplNotes(false, true, kNoCymbal));
    check("OPL2EX: FM without the top cymbal sounds exactly as on the plain OPL2",
          rms(opl2ex.l) > kSilent && sameOnLeft(opl2ex, opl2));
    check("  (the waveform select is in effect in that comparison)",
          maxDiff(opl2.l, plain.l) > kSilent);
    check("  (the Y8950 ignores waveform select, so it differs there)",
          maxDiff(play("Y8950", oplNotes(true, true, kNoCymbal)).l, opl2.l) > kSilent);

    // CY の位相は 080h / 280h で、サインの 45 度。素の OPL2 (100h / 300h) は頂点
    Out cyEx = play("OPL2EX", concat({ opl2exHardLeft(), oplNotes(false, false, 0x02) }));
    Out cyPlain = play("OPL2", oplNotes(false, false, 0x02));
    check("OPL2EX: the top cymbal is sin 45 degrees of the plain OPL2's (080h / 280h)",
          rms(cyPlain.l) > kSilent && std::fabs(rms(cyEx.l) / rms(cyPlain.l) - kCentreGain) < 0.01);
    // 符号は 280h と 300h で同じく負、080h と 100h で正なので、波形は素の OPL2 と比例する
    double sxy = 0.0;
    for (size_t i = 0; i < cyEx.l.size(); ++i) sxy += (double)cyEx.l[i] * cyPlain.l[i];
    const double corr = sxy / (rms(cyEx.l) * rms(cyPlain.l) * (double)cyEx.l.size());
    check("  (and it follows the plain OPL2's waveform sign for sign)", corr > 0.99);

    // b5 を 0 にしている間に書いた波形は憶えられ、b5 を立てると効く
    const Regs late = concat({ oplNotes(false, true, kNoCymbal), { { 0x01, 0x20 } } });
    check("OPL2EX: waveforms written while 01h b5 is 0 take effect when b5 is set",
          sameOnLeft(play("OPL2EX", concat({ opl2exHardLeft(), late })), opl2));
    check("  (the plain OPL2 drops them)", same(play("OPL2", late), plain));
    const Regs cleared = concat({ oplNotes(true, true, kNoCymbal), { { 0x01, 0x00 } } });
    check("OPL2EX: clearing 01h b5 turns every slot back to a sine",
          sameOnLeft(play("OPL2EX", concat({ opl2exHardLeft(), cleared })), plain));
    check("  (the plain OPL2 keeps the waveforms)", maxDiff(play("OPL2", cleared).l, plain.l) > kSilent);

    // 01h の b5 のほか (TEST) は効かない
    const Regs test = concat({ oplNotes(true, true, kNoCymbal), { { 0x01, 0x2F } } });
    check("OPL2EX: the test bits of 01h change nothing",
          sameOnLeft(play("OPL2EX", concat({ opl2exHardLeft(), test })), opl2));
    check("  (on the plain OPL2 they do)", maxDiff(play("OPL2", test).l, opl2.l) > kSilent);

    // リズムの BD で CON = 1 (C6h = 09h) なら、鳴るのはキャリアだけ。変調器を AR = 0 で
    // 黙らせても同じ音になる
    const Regs bd = beforeKeys(oplNotes(false, false, 0x10), { { 0xC6, 0x09 } });
    const Regs bdMuted = beforeKeys(bd, { { 0x70, 0x04 } });
    Out bdEx = play("OPL2EX", bd);
    check("OPL2EX: with the rhythm on and CON = 1 the BD is the carrier alone",
          audible(bdEx) && same(bdEx, play("OPL2EX", bdMuted)));
    // 同じ音色の ch6 をメロディで鳴らすと CON = 1 で変調器が足されるので、黙らせた差が出る
    auto asMelody = [](Regs r) {
        r.back() = { 0xBD, 0x00 };
        r.push_back({ 0xB6, 0x31 });
        return r;
    };
    check("  (as a melody channel with CON = 1 the modulator is heard)",
          maxDiff(play("OPL2EX", asMelody(bd)).l, play("OPL2EX", asMelody(bdMuted)).l) > kSilent);
    Out bdPlain = play("OPL2", bd);
    check("OPL2: with the rhythm on and CON = 1 the BD is the carrier alone as well",
          audible(bdPlain) && same(bdPlain, play("OPL2", bdMuted)));
}

void testOpl2exAdpcm() {
    Out opl2ex = play("OPL2EX", withAdpcm(adpcmPlay(0x00)));
    Out empty = play("OPL2EX", withAdpcm(adpcmPlay(0x00), false));
    check("OPL2EX: the ADPCM plays", audible(opl2ex));
    check("  (the plain OPL2 has no ADPCM)", silent(play("OPL2", withAdpcm(adpcmPlay(0x00)))));

    // 空のメモリも 0 のニブルとして復号されて直流が積み上がるので、無音ではなく空のときと比べる
    check("OPL2EX: bit 0 of 08h (ROM) makes the sample memory read 0",
          same(play("OPL2EX", withAdpcm(adpcmPlay(0x01))), empty) && maxDiff(empty.l, opl2ex.l) > kSilent);

    auto byRegisters = [](Engine& e, uint32_t id) {
        e.write(id, adpcmWrite(adpcmData(kAdpcmBytes)));
        e.write(id, adpcmPlay(0x00));
    };
    check("OPL2EX: sample RAM written through 0Fh plays like SetMemory",
          same(play("OPL2EX", byRegisters), opl2ex));

    check("OPL2EX: 07h b3 (SP-OFF) mutes the ADPCM",
          allZero(play("OPL2EX", withAdpcm(adpcmPlay(0x00, 0, kAdpcmBytes, 0xA8))).l));

    Regs no12h;
    for (const Reg& r : adpcmPlay(0x00)) if (r.reg != 0x12) no12h.push_back(r);
    check("OPL2EX: 12h is 255 after a reset", same(play("OPL2EX", withAdpcm(no12h)), opl2ex));
    check("  (and 12h sets the level)",
          maxDiff(play("OPL2EX", withAdpcm(concat({ adpcmPlay(0x00), { { 0x12, 0x40 } } }))).l, opl2ex.l) > kSilent);

    // Y8960 の仕様で廃止されたレジスタ: キーボード、プリスケール、DA / AD、I/O、PCM。
    // 書く値は、試験が 12h (EG-CTRL) と 10h (DELTA-N) に書く値と違うものにする
    Regs abolished;
    for (int r : { 0x05, 0x06, 0x0D, 0x0E, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A })
        abolished.push_back({ (uint8_t)r, 0x40 });
    check("OPL2EX: the abolished registers change nothing",
          same(play("OPL2EX", withAdpcm(concat({ adpcmPlay(0x00), abolished }))), opl2ex));

    Out other = play("OPL2EX", [](Engine& e, uint32_t id) {
        uint32_t second = e.add("OPL2EX");
        auto data = adpcmData(kAdpcmBytes);
        A.SetMemory(e.h, id, "ADPCM_B", data.data(), (uint32_t)data.size());
        e.write(second, adpcmPlay(0x00));
    });
    check("OPL2EX: each chip has its own sample RAM",
          same(other, empty) && maxDiff(empty.l, opl2ex.l) > kSilent);

    Engine e;
    uint32_t id = e.add("OPL2EX");
    std::vector<uint8_t> big(300 * 1024, 0x77);
    check("OPL2EX: SetMemory larger than 256KB is clipped, not rejected",
          A.SetMemory(e.h, id, "ADPCM_B", big.data(), (uint32_t)big.size()) == FM_OK);
}

// OPL 系: ch だけを鳴らす
Regs oplNote(int ch) {
    const uint8_t mod = (uint8_t)((ch / 3) * 8 + ch % 3), car = (uint8_t)(mod + 3);
    return {
        { (uint8_t)(0x20 + mod), 0x01 }, { (uint8_t)(0x20 + car), 0x01 },
        { (uint8_t)(0x40 + mod), 0x10 }, { (uint8_t)(0x40 + car), 0x00 },
        { (uint8_t)(0x60 + mod), 0xF4 }, { (uint8_t)(0x60 + car), 0xF4 },
        { (uint8_t)(0x80 + mod), 0x24 }, { (uint8_t)(0x80 + car), 0x24 },
        { (uint8_t)(0xC0 + ch), 0x08 },
        { (uint8_t)(0xA0 + ch), 0x41 },
        { (uint8_t)(0xB0 + ch), 0x31 },                   // key on, block 4
    };
}

void testOpl2exPan() {
    const Regs note = oplNote(0);
    Out center = play("OPL2EX", note);
    auto panned = [&](uint8_t pan) { return play("OPL2EX", concat({ opl2exPan(0, pan), note })); };
    Out left = panned(1), right = panned(255);
    check("OPL2EX: a channel sounds on both sides alike until F6h-FEh are written",
          audible(center) && center.l == center.r);
    check("OPL2EX: pan 128 is the centre, and the undefined 0 is hard left like 1",
          same(panned(128), center) && same(panned(0), left) && !same(left, center));
    check("OPL2EX: pan 1 is hard left, exactly the plain OPL2's output",
          sameOnLeft(left, play("OPL2", note)));
    check("OPL2EX: pan 255 is hard right", right.r == left.l && allZero(right.l));
    check("OPL2EX: the centre is equal power (cos 45 degrees each side)",
          std::fabs(rms(center.l) / rms(left.l) - kCentreGain) < 0.01);
    Out p64 = panned(64);
    check("OPL2EX: pan 64 leans left by the equal power law",
          std::fabs(rms(p64.r) / rms(p64.l) - panTan(64)) < 0.01 &&
          std::fabs((rms(p64.l) * rms(p64.l) + rms(p64.r) * rms(p64.r)) /
                    (rms(left.l) * rms(left.l)) - 1.0) < 0.02);

    Out ch0Left  = play("OPL2EX", concat({ opl2exPan(0, 1), oplNote(0) }));
    Out ch1Right = play("OPL2EX", concat({ opl2exPan(1, 255), oplNote(1) }));
    Out apart    = play("OPL2EX", concat({ opl2exPan(0, 1), opl2exPan(1, 255), oplNote(0), oplNote(1) }));
    check("OPL2EX: each channel has its own position",
          apart.l == ch0Left.l && apart.r == ch1Right.r);

    // リズムの音は、使うスロットのチャンネルの定位に従う。keys は BDh の下位 5 ビット
    struct Drums { int ch; uint8_t keys; const char* what; };
    const Drums drums[] = {
        { 6, 0x10, "FCh places BD" },
        { 7, 0x09, "FDh places HH and SD" },
        { 8, 0x06, "FEh places TOM and CYM" },
    };
    for (const Drums& d : drums) {
        Regs pans;
        for (int ch = 6; ch < 9; ++ch) pans.push_back(opl2exPan(ch, (uint8_t)(ch == d.ch ? 1 : 255))[0]);
        Out all  = play("OPL2EX", concat({ pans, oplNotes(true, false, 0x1F) }));
        Out only = play("OPL2EX", concat({ opl2exPan(6, 1), opl2exPan(7, 1), opl2exPan(8, 1),
                                           oplNotes(true, false, d.keys) }));
        // 左端の倍率 1 は定位を持たない音の倍率と同じなので、R が 0 であることも見る
        check(std::string("OPL2EX: ") + d.what,
              rms(only.l) > kSilent && allZero(only.r) && all.l == only.l);
    }

    // ADPCM は FFh に従い、FM の定位とは別。
    // 後から書いたほうが勝つので、動かないはずの側を後に書く
    Out adpcmLeft = play("OPL2EX", withAdpcm(concat({ opl2exPan(9, 1), adpcmPlay(0x00) })));
    Out adpcmCenter = play("OPL2EX", withAdpcm(adpcmPlay(0x00)));
    check("OPL2EX: the ADPCM sounds on both sides alike until FFh is written",
          audible(adpcmCenter) && adpcmCenter.l == adpcmCenter.r);
    check("OPL2EX: FFh places the ADPCM, and F6h-FEh do not",
          rms(adpcmLeft.l) > kSilent && allZero(adpcmLeft.r) &&
          same(play("OPL2EX", withAdpcm(concat({ opl2exPan(9, 1), opl2exFmPan(255), adpcmPlay(0x00) }))),
               adpcmLeft));
    Out adpcmRight = play("OPL2EX", withAdpcm(concat({ opl2exPan(9, 255), adpcmPlay(0x00) })));
    check("OPL2EX: FFh 255 puts the ADPCM hard right",
          adpcmRight.r == adpcmLeft.l && allZero(adpcmRight.l));
    check("OPL2EX: the ADPCM centre is equal power too",
          std::fabs(rms(adpcmCenter.l) / rms(adpcmLeft.l) - kCentreGain) < 0.01);
    // メロディの 9 チャンネルとリズムの 5 音の両方で見る。CY は素の OPL2 と位相が違うので外す
    Regs nine;
    for (int ch = 0; ch < 9; ++ch) nine = concat({ nine, oplNote(ch) });
    auto fmStays = [](const Regs& notes) {
        return sameOnLeft(play("OPL2EX", concat({ opl2exFmPan(1), opl2exPan(9, 255), notes })),
                          play("OPL2", notes));
    };
    check("OPL2EX: FFh does not move the FM channels",
          fmStays(nine) && fmStays(oplNotes(true, true, 0x1F & ~0x02)));
}

// ADPCM は再生が止まると 0 を出す。最後に復号した値を出し続けると直流が乗る。
// 止まり方は 3 つで、停止アドレスに届く場合だけは kFrames のうちに届く短いデータで見る
void testAdpcmStop() {
    struct Stop { const char* what; uint32_t bytes; Regs regs; };
    const Stop stops[] = {
        { "reaching the stop address", 256,         {} },                 // 約 990 フレーム
        { "07h b0 (RESET)",            kAdpcmBytes, { { 0x07, 0x01 } } },
        { "clearing 07h b7 (START)",   kAdpcmBytes, { { 0x07, 0x00 } } },
    };
    for (const Stop& s : stops) {
        for (const char* chip : { "Y8950", "OPL2EX" }) {
            Engine e;
            uint32_t id = e.add(chip);
            withAdpcm(adpcmPlay(0x00, 0, s.bytes))(e, id);
            Out head = e.render(200);
            e.write(id, s.regs);
            Out tail = e.render();
            check(std::string(chip) + ": ADPCM puts out zero after " + s.what,
                  rms(head.l) > kSilent && zeroInSecondHalf(tail));
        }
    }
}

// YM2149 1 系統ぶん。base は SSGEX では 0x00 (SSG-1) か 0x10 (SSG-2)
// A: トーン、B: トーン + エンベロープ、C: ノイズ
Regs ssgNotes(uint8_t base) {
    auto r = [base](uint8_t reg, uint8_t val) { return Reg{ (uint8_t)(base + reg), val }; };
    return {
        r(0x00, 0x00), r(0x01, 0x01),
        r(0x02, 0xC0), r(0x03, 0x00),
        r(0x06, 0x10),
        r(0x07, 0x1C),                  // トーン A/B、ノイズ C
        r(0x08, 0x0F), r(0x09, 0x10), r(0x0A, 0x0C),
        r(0x0B, 0x00), r(0x0C, 0x02), r(0x0D, 0x0E),
    };
}

// ch のトーンだけを鳴らす
Regs ssgTone(uint8_t base, int ch) {
    return {
        { (uint8_t)(base + ch * 2), 0x00 }, { (uint8_t)(base + ch * 2 + 1), 0x01 },
        { (uint8_t)(base + 0x07), (uint8_t)(0x3F & ~(1 << ch)) },
        { (uint8_t)(base + 0x08 + ch), 0x0F },
    };
}

// unit は 0 が SSG-1、1 が SSG-2
Regs ssgVolume(int unit, int ch, uint8_t volume) {
    return { { (uint8_t)(0x20 + unit * 4 + ch), volume } };
}

Regs ssgPan(int unit, int ch, uint8_t pan) {
    return { { (uint8_t)(0x28 + unit * 4 + ch), pan } };
}

// 左端の倍率はちょうど 1 なので、L が素の SSG の出力そのものになる
Regs ssgHardLeft(int unit) {
    return concat({ ssgPan(unit, 0, 1), ssgPan(unit, 1, 1), ssgPan(unit, 2, 1) });
}

void testSsgs() {
    Out ssg  = play("SSG", kSsgClock, ssgNotes(0x00));
    Out ssg1 = play("SSGEX", kSsgClock, concat({ ssgHardLeft(0), ssgNotes(0x00) }));
    check("SSGEX: SSG-1 hard left sounds exactly as the plain SSG",
          audible(ssg) && ssg1.l == ssg.l && allZero(ssg1.r));
    check("SSGEX: SSG-2 (10h-1Fh, positions 2Ch-2Eh) sounds exactly the same",
          same(play("SSGEX", kSsgClock, concat({ ssgHardLeft(1), ssgNotes(0x10) })), ssg1));
    // 6144000 は、YMZ705 のように分周する (5.12MHz 以上で 1/3) と食い違う値
    check("SSGEX: clock is the SSG's own clock, not divided",
          play("SSGEX", 6144000, concat({ ssgHardLeft(0), ssgNotes(0x00) })).l ==
          play("SSG", 6144000, ssgNotes(0x00)).l);
    check("SSGEX: a silent chip puts out exactly zero", [] {
        Out o = play("SSGEX", Regs{});
        return allZero(o.l) && allZero(o.r);
    }());

    // 定位。center は書かなかったときの出力
    Out center = play("SSGEX", ssgTone(0x00, 0));
    auto panned = [](uint8_t pan) {
        return play("SSGEX", concat({ ssgPan(0, 0, pan), ssgTone(0x00, 0) }));
    };
    Out left = panned(1), right = panned(255);
    check("SSGEX: a channel sounds on both sides alike until a position is written",
          audible(center) && center.l == center.r);
    check("SSGEX: pan 128 is the centre, and the undefined 0 is hard left like 1",
          same(panned(128), center) && same(panned(0), left) && !same(left, center));
    check("SSGEX: pan 1 is hard left", rms(left.l) > kSilent && allZero(left.r));
    check("SSGEX: pan 255 is hard right", right.r == left.l && allZero(right.l));
    check("SSGEX: the centre is equal power (cos 45 degrees each side)",
          std::fabs(rms(center.l) / rms(left.l) - kCentreGain) < 0.01);
    Out p64 = panned(64), p192 = panned(192);
    check("SSGEX: pan 64 leans left by the equal power law",
          std::fabs(rms(p64.r) / rms(p64.l) - panTan(64)) < 0.01 &&
          std::fabs((rms(p64.l) * rms(p64.l) + rms(p64.r) * rms(p64.r)) /
                    (rms(left.l) * rms(left.l)) - 1.0) < 0.02);
    check("SSGEX: pan 192 leans right by the equal power law",
          std::fabs(rms(p192.r) / rms(p192.l) - panTan(192)) < 0.01);

    // 音量
    auto volume = [](uint8_t v) {
        return play("SSGEX", concat({ ssgVolume(0, 0, v), ssgTone(0x00, 0) }));
    };
    check("SSGEX: volume 128 is the default", same(volume(128), center));
    check("SSGEX: volume 0 silences the channel", [&] {
        Out o = volume(0);
        return allZero(o.l) && allZero(o.r);
    }());
    check("SSGEX: volume 64 halves the level",
          std::fabs(rms(volume(64).l) / rms(center.l) - 0.5) < 0.01);
    check("SSGEX: volumes above 128 are held at 128",
          same(volume(129), center) && same(volume(255), center));

    // チャンネルごと、系統ごとに独立している
    Out aLeft  = play("SSGEX", concat({ ssgPan(0, 0, 1), ssgTone(0x00, 0) }));
    Out bRight = play("SSGEX", concat({ ssgPan(0, 1, 255), ssgTone(0x00, 1) }));
    Out both   = play("SSGEX", concat({ ssgPan(0, 0, 1), ssgPan(0, 1, 255), ssgTone(0x00, 0),
                                       ssgTone(0x00, 1), { { 0x07, 0x3C } } }));
    check("SSGEX: each channel of a unit has its own position",
          both.l == aLeft.l && both.r == bRight.r);
    Out bOnly = play("SSGEX", ssgTone(0x00, 1));
    check("SSGEX: each channel of a unit has its own volume",
          same(play("SSGEX", concat({ ssgVolume(0, 0, 0), ssgTone(0x00, 0),
                                     ssgTone(0x00, 1), { { 0x07, 0x3C } } })), bOnly));
    Out unit2 = play("SSGEX", ssgTone(0x10, 0));
    check("SSGEX: the volumes of SSG-1 (20h-22h) and SSG-2 (24h-26h) are separate",
          audible(unit2) &&
          same(play("SSGEX", concat({ ssgVolume(0, 0, 0), ssgTone(0x10, 0) })), unit2) &&
          silent(play("SSGEX", concat({ ssgVolume(1, 0, 0), ssgTone(0x10, 0) }))));
    // 2 系統は足し合わされるだけなので、同時に鳴らした出力は別々に鳴らした和になる
    Out unit1Only = play("SSGEX", ssgNotes(0x00));
    Out unit2Only = play("SSGEX", ssgTone(0x10, 1));
    Out together  = play("SSGEX", concat({ ssgNotes(0x00), ssgTone(0x10, 1) }));
    double d = 0.0;
    for (size_t i = 0; i < together.l.size(); ++i)
        d = std::fmax(d, std::fabs((double)together.l[i] - ((double)unit1Only.l[i] + unit2Only.l[i])));
    check("SSGEX: SSG-1 and SSG-2 are separate units that sound together",
          audible(unit2Only) && d < 1e-6);
    Out unit2Right = play("SSGEX", concat({ ssgPan(1, 0, 255), ssgTone(0x10, 0) }));
    Out units = play("SSGEX", concat({ ssgPan(0, 0, 1), ssgTone(0x00, 0),
                                      ssgPan(1, 0, 255), ssgTone(0x10, 0) }));
    check("SSGEX: the two units sit on opposite sides at once",
          units.l == aLeft.l && units.r == unit2Right.r);

    // 未接続: GPIO (0Eh/0Fh、1Eh/1Fh。1Fh の下位 4bit は基板の LED)、
    // 20h-2Fh の 4 個ずつの組の 4 個目、30h 以降
    Regs junk;
    for (int r : { 0x0E, 0x0F, 0x1E, 0x1F, 0x23, 0x27, 0x2B, 0x2F }) junk.push_back({ (uint8_t)r, 0xFF });
    for (int r = 0x30; r < 0x100; ++r) junk.push_back({ (uint8_t)r, 0xFF });
    check("SSGEX: registers it does not have change nothing",
          same(play("SSGEX", concat({ junk, ssgNotes(0x00) })), unit1Only));
}

// 標準の SCC の窓 (port 0)。5 チャンネルに別々の波形・周波数・音量を入れ、
// sounding のビットが立ったチャンネルだけを鳴らす。CH3 と CH4 は波形を共有する。
// 鳴らさないチャンネルは 8Fh ではなく音量 0 で黙らせる。emu2212 はリセット直後に
// 全チャンネルを有効にしていて、8Fh の変更は各チャンネルの波形が 1 周したときに効くため
Regs sccNotes(uint8_t sounding = 0x1F) {
    Regs r;
    for (int i = 0; i < 32; ++i) {
        r.push_back({ (uint8_t)(0x00 + i), (uint8_t)(i < 16 ? 0x70 : 0x90) });
        r.push_back({ (uint8_t)(0x20 + i), (uint8_t)(i * 8 - 128) });
        r.push_back({ (uint8_t)(0x40 + i), (uint8_t)((i < 16 ? i : 31 - i) * 16 - 120) });
        r.push_back({ (uint8_t)(0x60 + i), (uint8_t)(i % 4 < 2 ? 0x50 : 0xC0) });
    }
    static const uint16_t freq[5] = { 0x0FE, 0x150, 0x1C0, 0x0A0, 0x230 };
    static const uint8_t volume[5] = { 0x0F, 0x0C, 0x0A, 0x0E, 0x08 };
    for (int ch = 0; ch < 5; ++ch) {
        r.push_back({ (uint8_t)(0x80 + ch * 2), (uint8_t)(freq[ch] & 0xFF) });
        r.push_back({ (uint8_t)(0x81 + ch * 2), (uint8_t)(freq[ch] >> 8) });
        r.push_back({ (uint8_t)(0x8A + ch), (uint8_t)((sounding >> ch) & 1 ? volume[ch] : 0) });
    }
    r.push_back({ 0x8F, 0x1F });
    return r;
}

// 9900h-9904h は port 1 の 00h-04h
Regs sccexPan(int ch, uint8_t pan) {
    return { { (uint8_t)ch, pan, 1 } };
}

Regs sccexPans(uint8_t pan) {
    Regs r;
    for (int ch = 0; ch < 5; ++ch) r.push_back({ (uint8_t)ch, pan, 1 });
    return r;
}

Out playAt(const char* chip, uint32_t clock, uint32_t rate, const Regs& regs, uint32_t frames = kFrames) {
    Engine e(rate);
    uint32_t id = e.add(chip, clock);
    e.write(id, regs);
    return e.render(frames);
}

// 上向きのゼロ交差から周波数を測る。最初の 0.1 秒は飛ばす
double measureFrequency(const std::vector<float>& v, uint32_t rate) {
    double first = -1.0, last = -1.0;
    long cycles = 0;
    for (size_t n = rate / 10 + 1; n < v.size(); ++n) {
        if (v[n - 1] < 0.0f && v[n] >= 0.0f) {
            const double t = (double)(n - 1) + (double)(-v[n - 1]) / (double)(v[n] - v[n - 1]);
            if (first < 0.0) first = t;
            else ++cycles;
            last = t;
        }
    }
    return cycles / ((last - first) / rate);
}

void testSccex() {
    Out scc = play("SCC", sccNotes());
    Out left = play("SCCEX", concat({ sccexPans(1), sccNotes() }));
    check("SCCEX: hard left sounds exactly as the plain SCC", audible(scc) && sameOnLeft(left, scc));
    Out right = play("SCCEX", concat({ sccexPans(255), sccNotes() }));
    check("SCCEX: pan 255 is hard right", right.r == scc.l && allZero(right.l));
    Out slowScc = play("SCC", kClock / 2, sccNotes());
    check("SCCEX: clock means the same as for the SCC chip",
          sameOnLeft(play("SCCEX", kClock / 2, concat({ sccexPans(1), sccNotes() })), slowScc) &&
          slowScc.l != scc.l);

    // 3.579545 MHz・48 kHz で、CH.A の矩形波 (TP = 0FEh) が clock / (32 × (TP + 1)) で鳴る
    const double expected = kClock / (32.0 * (0x0FE + 1));
    const uint32_t twoSeconds = kRate * 2;
    const double exHz = measureFrequency(playAt("SCCEX", kClock, kRate, sccNotes(0x01), twoSeconds).l, kRate);
    const double sharpHz = measureFrequency(
        playAt("SCCEX", (uint32_t)(kClock * 1.0007), kRate, sccNotes(0x01), twoSeconds).l, kRate);
    check("SCCEX: at 3.579545 MHz the pitch is clock / (32 (TP + 1))", std::fabs(exHz / expected - 1.0) < 1e-4);
    check("  (a clock 0.07% higher is told apart)", sharpHz / expected - 1.0 > 5e-4);

    // 9890h-989Fh は 9880h-988Fh のミラー
    Regs mirrored, moved;
    for (const Reg& r : sccNotes()) {
        mirrored.push_back({ (uint8_t)(r.reg >= 0x80 ? r.reg + 0x10 : r.reg), r.val });
        moved.push_back({ (uint8_t)(r.reg >= 0x80 ? r.reg + 0x20 : r.reg), r.val });
    }
    check("SCCEX: 9890h-989Fh mirror 9880h-988Fh",
          same(play("SCCEX", mirrored), play("SCCEX", sccNotes())));
    check("  (moved to 98A0h-98AFh, the same writes are dropped)", silent(play("SCCEX", moved)));
    check("SCC: 9890h-989Fh mirror 9880h-988Fh as well",
          same(play("SCC", mirrored), play("SCC", sccNotes())));

    Out center = play("SCCEX", sccNotes());
    check("SCCEX: the channels sound on both sides alike until 9900h-9904h are written",
          audible(center) && center.l == center.r);
    const Out sccexLeft = play("SCCEX", concat({ sccexPans(1), sccNotes() }));
    check("SCCEX: pan 128 is the centre, and the undefined 0 is hard left like 1",
          same(play("SCCEX", concat({ sccexPans(128), sccNotes() })), center) &&
          same(play("SCCEX", concat({ sccexPans(0), sccNotes() })), sccexLeft) && !same(sccexLeft, center));
    check("SCCEX: the centre is equal power (cos 45 degrees each side)",
          std::fabs(rms(center.l) / rms(sccexLeft.l) - kCentreGain) < 0.01);
    Out p64 = play("SCCEX", concat({ sccexPan(0, 64), sccNotes(0x01) }));
    check("SCCEX: pan 64 leans left by the equal power law",
          std::fabs(rms(p64.r) / rms(p64.l) - panTan(64)) < 0.01);

    // k だけを左端、ほかを右端に置き、素の SCC で k だけを鳴らした音と、k 以外を鳴らした音に
    // 分かれるかを見る。番地のずれとチャンネルの取り違えを捕まえる
    bool mapped = true;
    for (int k = 0; k < 5; ++k) {
        Out split = play("SCCEX", concat({ sccexPans(255), sccexPan(k, 1), sccNotes() }));
        Out only = play("SCC", sccNotes((uint8_t)(1 << k)));
        Out rest = play("SCC", sccNotes((uint8_t)(0x1F & ~(1 << k))));
        mapped = mapped && audible(only) && split.l == only.l && split.r == rest.l;
    }
    check("SCCEX: 9900h-9904h place channels A-E in that order", mapped);

    // 窓や定位に紛れ込めば音が変わる値を、鳴らしたあとに書く。
    // 0x98 / 0x99 は、番地の上位バイトを port に取る読み方でなら届く番地
    Regs junk;
    for (int r = 0x05; r < 0x100; ++r) junk.push_back({ (uint8_t)r, 0x01, 1 });
    for (uint32_t port : { 2u, 0x98u, 0x99u, 0xFFu })
        for (int r = 0; r < 5; ++r) junk.push_back({ (uint8_t)r, 0x01, port });
    check("SCCEX: port 1 past 04h and ports 2 and above change nothing",
          same(play("SCCEX", concat({ sccNotes(), junk })), center));
}

void testMemoryApi() {
    constexpr uint32_t kSpace = 256 * 1024;
    const auto data = adpcmData(kAdpcmBytes);
    std::vector<uint8_t> block(kSpace, 0);
    Engine e;
    bool lists = true;
    for (const char* name : kChips) {
        uint32_t id = e.add(name);
        const Names expected = !std::strcmp(name, "Y8950")  ? Names{ "ADPCM_B", "ADPCM_B_ROMMODE" }
                             : !std::strcmp(name, "OPL2EX") ? Names{ "ADPCM_B" } : Names{};
        const Names memories = listNames(A.GetMemoryCount, A.GetMemoryName, e, id);
        if (memories != expected || listNames(A.GetMemoryCount, A.GetMemoryName, e, id) != memories) {
            std::printf("  %s has %u memories\n", name, A.GetMemoryCount(e.h, id));
            lists = false;
        }
    }
    check("memories: Y8950 has ADPCM_B and ADPCM_B_ROMMODE, OPL2EX has ADPCM_B", lists);
    check("GetMemoryCount is 0 and GetMemoryName is null for an unknown chip_id",
          A.GetMemoryCount(e.h, 1000) == 0 && A.GetMemoryName(e.h, 1000, 0) == nullptr);
    check("GetMemoryName is null past the last memory",
          A.GetMemoryName(e.h, kY8950, 2) == nullptr && A.GetMemoryName(e.h, kOpl2ex, 1) == nullptr &&
          A.GetMemoryName(e.h, kOpl2, 0) == nullptr);

    auto rejected = [&](uint32_t id, const char* memory) {
        return A.SetMemory(e.h, id, memory, data.data(), 16) == FM_ERR_INVALID_ARG &&
               A.SetMemoryEx(e.h, id, memory, 0, block.data(), 16, FM_ACCESS_ROM) == FM_ERR_INVALID_ARG;
    };
    check("SetMemory / SetMemoryEx reject a memory the chip does not have",
          rejected(kOpl2ex, "ADPCM_B_ROMMODE") && rejected(kOpl2, "ADPCM_B") &&
          rejected(kY8950, "PCM") && rejected(kY8950, "ADPCM_A"));
    check("SetMemory / SetMemoryEx match the whole name, case sensitively",
          rejected(kY8950, "adpcm_b") && rejected(kY8950, "ADPCM") && rejected(kY8950, "ADPCM_B_ROM") &&
          rejected(kY8950, "ADPCM_B_ROMMODEX") && rejected(kY8950, ""));
    check("SetMemory / SetMemoryEx reject a null name and an unknown chip_id",
          rejected(kY8950, nullptr) && rejected(1000, "ADPCM_B"));

    bool accepted = true;
    for (uint32_t id = 0; id < kChipCount; ++id) {
        const uint32_t n = A.GetMemoryCount(e.h, id);
        for (uint32_t i = 0; i < n; ++i) {
            const char* name = A.GetMemoryName(e.h, id, i);
            accepted = accepted &&
                A.SetMemory(e.h, id, name, data.data(), (uint32_t)data.size()) == FM_OK &&
                A.SetMemoryEx(e.h, id, name, 0, block.data(), kSpace, FM_ACCESS_RAM) == FM_OK;
        }
    }
    check("every listed memory is accepted by SetMemory and SetMemoryEx", accepted);

    // ROM モードは 32 バイト単位だが、0 番地から読み終える前に止めるので、RAM モードで
    // 同じデータを鳴らしたものと一致する
    const Out ref   = play("Y8950", withAdpcm(adpcmPlay(0x00)));
    const Out empty = play("Y8950", withAdpcm(adpcmPlay(0x00), false));
    auto romModeFilled = [&](uint8_t reg08) {
        return play("Y8950", [&](Engine& e, uint32_t id) {
            A.SetMemory(e.h, id, "ADPCM_B_ROMMODE", data.data(), (uint32_t)data.size());
            e.write(id, adpcmPlay(reg08));
        });
    };
    check("Y8950: SetMemory to ADPCM_B_ROMMODE plays in ROM mode", same(romModeFilled(0x01), ref));
    check("  (and leaves the RAM-mode memory empty)", same(romModeFilled(0x00), empty));
}

void testSetMemoryEx() {
    constexpr uint32_t kSpace = 256 * 1024;
    const auto data = adpcmData(kAdpcmBytes);
    const Out ref        = play("OPL2EX", withAdpcm(adpcmPlay(0x00)));
    const Out empty      = play("OPL2EX", withAdpcm(adpcmPlay(0x00), false));
    const Out refY8950   = play("Y8950",  withAdpcm(adpcmPlay(0x00)));
    const Out emptyY8950 = play("Y8950",  withAdpcm(adpcmPlay(0x00), false));

    // --- OPL2EX ---
    {
        std::vector<uint8_t> block(kSpace, 0);
        Engine e;
        uint32_t a = e.add("OPL2EX"), b = e.add("OPL2EX");
        bool ok = A.SetMemoryEx(e.h, a, "ADPCM_B", 0, block.data(), kSpace, FM_ACCESS_RAM) == FM_OK &&
                  A.SetMemoryEx(e.h, b, "ADPCM_B", 0, block.data(), kSpace, FM_ACCESS_RAM) == FM_OK;
        e.write(a, adpcmWrite(data));
        check("SetMemoryEx: a chip writes 0Fh straight into a RAM block",
              ok && std::equal(data.begin(), data.end(), block.begin()));
        e.write(b, adpcmPlay(0x00));
        check("SetMemoryEx: two OPL2EX share one RAM block", same(e.render(), ref));
    }
    {
        std::vector<uint8_t> block(kSpace, 0);
        Out o = play("OPL2EX", [&](Engine& e, uint32_t id) {
            A.SetMemoryEx(e.h, id, "ADPCM_B", 0, block.data(), kSpace, FM_ACCESS_RAM);
            std::copy(data.begin(), data.end(), block.begin());
            e.write(id, adpcmPlay(0x00));
        });
        check("SetMemoryEx: the chip sees what the caller wrote into a RAM block", same(o, ref));
    }
    {
        // 分割: 前半を 1 個目、後半を 2 個目の 0 番地に
        std::vector<uint8_t> block(kSpace, 0);
        std::copy(data.begin(), data.end(), block.begin() + kSpace / 2);
        auto split = [&](bool second) {
            Engine e;
            uint32_t a = e.add("OPL2EX"), b = e.add("OPL2EX");
            A.SetMemoryEx(e.h, a, "ADPCM_B", 0, block.data(), kSpace / 2, FM_ACCESS_RAM);
            A.SetMemoryEx(e.h, b, "ADPCM_B", 0, block.data() + kSpace / 2, kSpace / 2, FM_ACCESS_RAM);
            e.write(second ? b : a, adpcmPlay(0x00));
            return e.render();
        };
        check("SetMemoryEx: two OPL2EX split one block in halves",
              same(split(true), ref) && same(split(false), empty));
    }
    {
        // base: 64KB から先に置いたデータは 64KB から再生すると鳴り、0 番地は空いている
        std::vector<uint8_t> block(data);
        auto at = [&](uint32_t start) {
            return play("OPL2EX", [&](Engine& e, uint32_t id) {
                A.SetMemoryEx(e.h, id, "ADPCM_B", 0x10000, block.data(), (uint32_t)block.size(), FM_ACCESS_RAM);
                e.write(id, adpcmPlay(0x00, start));
            });
        };
        check("SetMemoryEx: base places a block, and addresses no block covers read 0",
              same(at(0x10000), ref) && same(at(0), empty));
    }
    {
        std::vector<uint8_t> rom(data);
        Out o = play("OPL2EX", [&](Engine& e, uint32_t id) {
            A.SetMemoryEx(e.h, id, "ADPCM_B", 0, rom.data(), (uint32_t)rom.size(), FM_ACCESS_ROM);
            e.write(id, adpcmWrite(std::vector<uint8_t>(kAdpcmBytes, 0x88)));
            e.write(id, adpcmPlay(0x00));
        });
        check("SetMemoryEx: writes to a ROM block are dropped", rom == data && same(o, ref));
    }
    {
        // SetMemory で入れた内容は、割り当てがある間は見えず、外すと戻る
        std::vector<uint8_t> block(kSpace, 0);
        auto legacy = [&](bool unmap) {
            return play("OPL2EX", [&](Engine& e, uint32_t id) {
                A.SetMemory(e.h, id, "ADPCM_B", data.data(), (uint32_t)data.size());
                A.SetMemoryEx(e.h, id, "ADPCM_B", 0, block.data(), kSpace, FM_ACCESS_RAM);
                if (unmap) A.SetMemoryEx(e.h, id, "ADPCM_B", 0, nullptr, kSpace, FM_ACCESS_ROM);
                e.write(id, adpcmPlay(0x00));
            });
        };
        check("SetMemoryEx: SetMemory contents hide while mapped and return when unmapped",
              same(legacy(false), empty) && same(legacy(true), ref));
    }
    {
        std::vector<uint8_t> block(kSpace, 0);
        Engine e;
        uint32_t x = e.add("OPL2EX"), opl2 = e.add("OPL2");
        bool ok = A.SetMemoryEx(e.h, x, "ADPCM_B", 0, block.data(), 4096, FM_ACCESS_RAM) == FM_OK;
        check("SetMemoryEx: overlapping a mapping is rejected",
              ok && A.SetMemoryEx(e.h, x, "ADPCM_B", 2048, block.data(), 4096, FM_ACCESS_RAM) == FM_ERR_INVALID_ARG);
        check("SetMemoryEx: a mapping next to another is accepted",
              A.SetMemoryEx(e.h, x, "ADPCM_B", 4096, block.data() + 4096, 4096, FM_ACCESS_RAM) == FM_OK);
        check("SetMemoryEx: size 0, an unknown access or chip_id is rejected",
              A.SetMemoryEx(e.h, x, "ADPCM_B", 0x20000, block.data(), 0, FM_ACCESS_RAM) == FM_ERR_INVALID_ARG &&
              A.SetMemoryEx(e.h, x, "ADPCM_B", 0x20000, block.data(), 16, (FmMemoryAccess)2) == FM_ERR_INVALID_ARG &&
              A.SetMemoryEx(e.h, 99, "ADPCM_B", 0x20000, block.data(), 16, FM_ACCESS_RAM) == FM_ERR_INVALID_ARG);
        check("SetMemoryEx: memory the chip does not have is rejected",
              A.SetMemoryEx(e.h, x, "ADPCM_B_ROMMODE", 0, block.data(), 16, FM_ACCESS_RAM) == FM_ERR_INVALID_ARG &&
              A.SetMemoryEx(e.h, opl2, "ADPCM_B", 0, block.data(), 16, FM_ACCESS_RAM) == FM_ERR_INVALID_ARG);
        check("SetMemoryEx: unmapping a range with nothing in it succeeds",
              A.SetMemoryEx(e.h, x, "ADPCM_B", 0x30000, nullptr, 16, FM_ACCESS_ROM) == FM_OK);
    }

    // --- Y8950 (素の emu8950。RAM はメモリ空間 1 つ分を丸ごと渡すときだけ) ---
    {
        std::vector<uint8_t> block(kSpace, 0);
        Engine e;
        uint32_t id = e.add("Y8950");
        bool ok = A.SetMemoryEx(e.h, id, "ADPCM_B", 0, block.data(), kSpace, FM_ACCESS_RAM) == FM_OK;
        e.write(id, adpcmWrite(data));
        check("SetMemoryEx Y8950: a whole-space RAM block is read and written in place",
              ok && std::equal(data.begin(), data.end(), block.begin()));
        e.write(id, adpcmPlay(0x00));
        check("SetMemoryEx Y8950: it plays what was written", same(e.render(), refY8950));
    }
    {
        std::vector<uint8_t> block(kSpace, 0);
        Engine e;
        uint32_t a = e.add("Y8950"), b = e.add("Y8950");
        A.SetMemoryEx(e.h, a, "ADPCM_B", 0, block.data(), kSpace, FM_ACCESS_RAM);
        A.SetMemoryEx(e.h, b, "ADPCM_B", 0, block.data(), kSpace, FM_ACCESS_RAM);
        e.write(a, adpcmWrite(data));
        e.write(b, adpcmPlay(0x00));
        check("SetMemoryEx Y8950: two Y8950 share one whole-space RAM block", same(e.render(), refY8950));
    }
    {
        std::vector<uint8_t> block(kSpace, 0);
        Engine e;
        uint32_t id = e.add("Y8950");
        check("SetMemoryEx Y8950: a RAM block that is not the whole space is unavailable",
              A.SetMemoryEx(e.h, id, "ADPCM_B", 0, block.data(), kSpace / 2, FM_ACCESS_RAM) == FM_ERR_UNAVAILABLE &&
              A.SetMemoryEx(e.h, id, "ADPCM_B", 4, block.data(), kSpace, FM_ACCESS_RAM) == FM_ERR_UNAVAILABLE);
    }
    {
        // ROM モードのメモリ。ROM モードは 32 バイト単位だが、0 番地から読み終える前に
        // 止めるので、RAM モードで同じデータを鳴らしたものと一致する
        std::vector<uint8_t> rom(data);
        std::vector<uint8_t> block(kSpace, 0);
        std::copy(data.begin(), data.end(), block.begin());
        auto romMode = [&](FmMemoryAccess access) {
            return play("Y8950", [&](Engine& e, uint32_t id) {
                uint8_t* p = access == FM_ACCESS_ROM ? rom.data() : block.data();
                uint32_t n = access == FM_ACCESS_ROM ? (uint32_t)rom.size() : kSpace;
                A.SetMemoryEx(e.h, id, "ADPCM_B_ROMMODE", 0, p, n, access);
                e.write(id, adpcmPlay(0x01));
            });
        };
        check("SetMemoryEx Y8950: ROM-mode memory takes a ROM block", same(romMode(FM_ACCESS_ROM), refY8950));
        check("SetMemoryEx Y8950: ROM-mode memory takes a whole-space RAM block", same(romMode(FM_ACCESS_RAM), refY8950));
        check("  (without a mapping, ROM mode does not play the data)",
              maxDiff(play("Y8950", withAdpcm(adpcmPlay(0x01))).l, refY8950.l) > kSilent);
    }
    {
        std::vector<uint8_t> zeros(kAdpcmBytes, 0);
        auto legacy = [&](bool unmap) {
            return play("Y8950", [&](Engine& e, uint32_t id) {
                A.SetMemory(e.h, id, "ADPCM_B", data.data(), (uint32_t)data.size());
                A.SetMemoryEx(e.h, id, "ADPCM_B", 0, zeros.data(), (uint32_t)zeros.size(), FM_ACCESS_ROM);
                if (unmap) A.SetMemoryEx(e.h, id, "ADPCM_B", 0, nullptr, kSpace, FM_ACCESS_ROM);
                e.write(id, adpcmPlay(0x00));
            });
        };
        check("SetMemoryEx Y8950: SetMemory contents hide while mapped and return when unmapped",
              same(legacy(false), emptyY8950) && same(legacy(true), refY8950));
    }
}

// ---------------------------------------------------------
//  TRPCM / KEYCLICK (Y8960 の turboR PCM と 1 ビット音)
// ---------------------------------------------------------
// 期待値は Y8960 の RTL の値から作る。PCM は 127 − (書いた値) をミキサーで 64 倍し、
// 1 ビット音は 2^14 の段で足す。エンジンの Y8960 のチップは、RTL のミキサーに入る値の 1/4 で出す
double pcmLevel(uint8_t x) { return (127.0 - x) * 64 / 4 / 32768; }
constexpr double kKeyClickOn = 16384.0 / 4 / 32768;

// Y8960 の PCM の分周器が数えるクロックと、二重バッファを渡す間隔 (クロック)
constexpr uint32_t kPcmClock = 21477270;
constexpr uint32_t kPcmPeriod = 1368;
// 48 kHz でちょうど 10 標本ごとに渡すクロック
constexpr uint32_t kPcmTenSamples = kPcmPeriod * kRate / 10;

void testTrpcm() {
    {
        Engine e;
        uint32_t id = e.add("TRPCM", kPcmClock);
        e.write(id, { { 0xA4, 0x00 } });
        check("TRPCM: muted after reset, whatever A4h holds", allEqual(e.render(), 0.0));
    }
    {
        Out single = play("TRPCM", kPcmClock, { { 0xA5, 0x02 } });
        Out twin = play("TRPCM", kPcmClock, { { 0xA5, 0x03 } });
        check("TRPCM: unmuted with nothing written gives 0 (the buffers reset to 127)",
              allEqual(twin, 0.0) && allEqual(single, 0.0));
    }

    // A5h = 02h: ミュートを外し、二重バッファを使わない
    bool levels = true;
    for (uint8_t x : { 0x00, 0x40, 0x7F, 0x80, 0xFF }) {
        Engine e;
        uint32_t id = e.add("TRPCM", kPcmClock);
        e.write(id, { { 0xA5, 0x02 }, { 0xA4, x } });
        if (!allEqual(e.render(100), pcmLevel(x))) {
            std::printf("  A4h = %02Xh\n", x);
            levels = false;
        }
    }
    check("TRPCM: single buffer outputs (127 - A4h) x 16 on L and R", levels);
    {
        Engine e;
        uint32_t id = e.add("TRPCM", kPcmClock);
        e.write(id, { { 0xA5, 0x02 }, { 0xA4, 0x00 } });
        Out a = e.render(5);
        e.write(id, { { 0xA4, 0xFF } });
        Out b = e.render(5);
        check("TRPCM: single buffer takes a write from the next sample",
              allEqual(a, pcmLevel(0x00)) && allEqual(b, pcmLevel(0xFF)));
    }

    // 二重バッファ (A5h = 03h)。A4h は、リセットから 1368 クロックごとに出力へ渡る。
    // 途中の書き込みは数え直させない
    {
        Engine e;
        uint32_t id = e.add("TRPCM", kPcmTenSamples);
        e.write(id, { { 0xA5, 0x03 }, { 0xA4, 0x00 } });
        Out first = e.render(10);
        Out second = e.render(5);
        e.write(id, { { 0xA4, 0xFF } });
        Out held = e.render(5);
        Out third = e.render(10);
        check("TRPCM: double buffer hands A4h over every 1368 clocks from reset",
              allEqual(first, 0.0) && allEqual(second, pcmLevel(0x00)) &&
              allEqual(held, pcmLevel(0x00)) && allEqual(third, pcmLevel(0xFF)));
    }
    // 実際のクロックでは、渡すのが標本の間に落ちる。その標本は前後の値の平均になる
    {
        Engine e;
        uint32_t id = e.add("TRPCM", kPcmClock);
        e.write(id, { { 0xA5, 0x03 }, { 0xA4, 0x00 } });
        Out o = e.render(8);
        const double handover = (double)kPcmPeriod / kPcmClock * kRate;  // 標本の数で 3.057
        double worst = 0.0;
        for (int n = 0; n < 8; ++n) {
            const double share = std::fmin(1.0, std::fmax(0.0, n + 1 - handover));
            worst = std::fmax(worst, std::fabs(o.l[n] - share * pcmLevel(0x00)));
        }
        check("TRPCM: the sample a hand-over falls in is the mean over it",
              worst <= 0.5 / 32768 + 1e-9 && o.l == o.r);
    }

    {
        Engine e;
        uint32_t id = e.add("TRPCM", kPcmClock);
        e.write(id, { { 0xA5, 0x00 }, { 0xA4, 0x00 } });
        Out muted = e.render(5);
        e.write(id, { { 0xA5, 0x02 } });
        Out open = e.render(5);
        e.write(id, { { 0xA5, 0x00 } });
        Out again = e.render(5);
        check("TRPCM: A5h b1 = 0 mutes", allEqual(muted, 0.0) && allEqual(open, pcmLevel(0x00)) &&
                                          allEqual(again, 0.0));
    }
    // SEL は録音入力を出力へ回す。Y8960 ではその入力が無音に固定してある
    {
        Engine e;
        uint32_t id = e.add("TRPCM", kPcmClock);
        e.write(id, { { 0xA5, 0x0A }, { 0xA4, 0x00 } });
        Out single = e.render(100);
        e.write(id, { { 0xA5, 0x0B } });
        Out twin = e.render(100);
        check("TRPCM: SEL (A5h b3) gives silence", allEqual(single, 0.0) && allEqual(twin, 0.0));
    }
    {
        auto run = [](uint8_t a5) {
            Engine e;
            uint32_t id = e.add("TRPCM", kPcmClock);
            e.write(id, { { 0xA5, a5 }, { 0xA4, 0x00 } });
            Out o = e.render(5);
            e.write(id, { { 0xA4, 0xC0 } });
            Out p = e.render(5);
            o.l.insert(o.l.end(), p.l.begin(), p.l.end());
            o.r.insert(o.r.end(), p.r.begin(), p.r.end());
            return o;
        };
        Out plain = run(0x02);
        check("TRPCM: FILT, SMPL and A5h b7-b5 change nothing",
              !allEqual(plain, 0.0) && same(run(0xF6), plain));
    }
    {
        Engine e;
        uint32_t id = e.add("TRPCM", kPcmClock);
        e.write(id, { { 0xA5, 0x02 }, { 0xA4, 0x40 } });
        for (int r = 0; r < 0x100; ++r)
            if (r != 0xA4 && r != 0xA5) e.write(id, { { (uint8_t)r, 0x00 } });
        check("TRPCM: other I/O addresses change nothing", allEqual(e.render(100), pcmLevel(0x40)));
    }
}

void testKeyclick() {
    Engine e;
    uint32_t id = e.add("KEYCLICK");
    check("KEYCLICK: silent after reset", allEqual(e.render(100), 0.0));

    auto after = [&](const Regs& regs) {
        e.write(id, regs);
        return e.render(10);
    };
    check("KEYCLICK: AAh b7 is the bit, 16384 / 4 when 1",
          allEqual(after({ { 0xAA, 0x80 } }), kKeyClickOn) && allEqual(after({ { 0xAA, 0x7F } }), 0.0));
    check("KEYCLICK: ABh 0Fh / 0Eh set and reset port C bit 7",
          allEqual(after({ { 0xAB, 0x0F } }), kKeyClickOn) && allEqual(after({ { 0xAB, 0x0E } }), 0.0));
    check("KEYCLICK: ABh bit set/reset does not look at b6-b4",
          allEqual(after({ { 0xAB, 0x7F } }), kKeyClickOn) && allEqual(after({ { 0xAB, 0x70 } }), kKeyClickOn) &&
          allEqual(after({ { 0xAB, 0x7E } }), 0.0));
    check("KEYCLICK: ABh bit set/reset of other bits changes nothing",
          allEqual(after({ { 0xAA, 0x80 }, { 0xAB, 0x0C }, { 0xAB, 0x00 }, { 0xAB, 0x01 } }), kKeyClickOn) &&
          allEqual(after({ { 0xAA, 0x00 }, { 0xAB, 0x0D }, { 0xAB, 0x03 } }), 0.0));
    check("KEYCLICK: ABh mode set (b7 = 1) clears port C bit 7",
          allEqual(after({ { 0xAA, 0x80 } }), kKeyClickOn) && allEqual(after({ { 0xAB, 0x82 } }), 0.0) &&
          allEqual(after({ { 0xAA, 0x80 } }), kKeyClickOn) && allEqual(after({ { 0xAB, 0x8F } }), 0.0));

    Regs junk;
    for (int r = 0; r < 0x100; ++r)
        if (r != 0xAA && r != 0xAB) junk.push_back({ (uint8_t)r, 0xFF });
    check("KEYCLICK: other I/O addresses change nothing",
          allEqual(after(junk), 0.0) && allEqual(after(concat({ { { 0xAA, 0x80 } }, junk })), kKeyClickOn));

    // RTL のミキサーは直流を切るが、こちらは SSG と同じく切らない
    check("KEYCLICK: the level holds for a second (no DC cut)", allEqual(e.render(kRate), kKeyClickOn));

    // RTL は、1 になったパルスを 42.95454 MHz の 512 クロックは保つ (約 11.9 µs)。
    // 出力の 1 サンプルより短い分は、そのサンプルの時間の平均になる
    {
        auto pulse = [](uint32_t rate, uint32_t high) {
            Engine p(rate);
            uint32_t pid = p.add("KEYCLICK");
            p.write(pid, { { 0xAB, 0x0F } });
            Out o;
            if (high) o = p.render(high);
            p.write(pid, { { 0xAB, 0x0E } });
            append(o, p.render(4));
            return o;
        };
        auto matches = [](const Out& o, std::initializer_list<double> want) {
            size_t i = 0;
            bool ok = o.l == o.r;
            for (double w : want) ok = ok && std::fabs(o.l[i++] - w * kKeyClickOn) <= 0.5 / 32768 + 1e-9;
            for (; i < o.l.size(); ++i) ok = ok && o.l[i] == 0.0f;
            return ok;
        };
        const double held = 512.0 / 42954540.0;
        check("KEYCLICK: a pulse shorter than a sample sounds for 512 clocks of the RTL",
              matches(pulse(48000, 0), { held * 48000 }) && matches(pulse(96000, 0), { 1.0, held * 96000 - 1.0 }));
        check("KEYCLICK: a pulse longer than that is not stretched",
              matches(pulse(48000, 1), { 1.0 }) && matches(pulse(96000, 2), { 1.0, 1.0 }));

        Engine again;
        uint32_t aid = again.add("KEYCLICK");
        again.write(aid, { { 0xAB, 0x0F } });
        again.render(2);
        again.write(aid, { { 0xAB, 0x0F }, { 0xAB, 0x0E } });
        check("KEYCLICK: writing 1 over 1 does not start a new pulse", allEqual(again.render(4), 0.0));
    }

    check("KEYCLICK: clock is not used",
          same(play("KEYCLICK", 1, { { 0xAA, 0x80 } }), play("KEYCLICK", kClock, { { 0xAA, 0x80 } })));
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: api_test <path to DSAemuEngine library>\n");
        return 2;
    }
    if (!loadApi(argv[1], A)) return 1;

    testChipList();
    testPartApi();
    testOpllParts();
    testOpll2();
    testOpllex();
    testOpllexPan();
    testOpllexSustainLevel();
    testOpllexVibrato();
    testOpllexHat();
    testOpllexSnare();
    testOpllexTestRegister();
    testConverterPhase();
    testOpl2exFm();
    testOpl2exAdpcm();
    testOpl2exPan();
    testAdpcmStop();
    testSsgs();
    testSccex();
    testMemoryApi();
    testSetMemoryEx();
    testTrpcm();
    testKeyclick();

    std::printf("%s (%d failed)\n", g_fails ? "FAILED" : "PASSED", g_fails);
    return g_fails ? 1 : 0;
}
