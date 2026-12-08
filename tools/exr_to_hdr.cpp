// ============================================================================
// exr_to_hdr.cpp - Conversor offline OpenEXR (scanline NONE / PIZ) -> Radiance HDR
//
// Decodifica arquivos OpenEXR com compressão NONE (0) ou PIZ (4), canais FLOAT
// ou HALF, e grava arquivos .hdr (Radiance 32-bit RLE RGBE) compatíveis com
// stb_image / OpenGL. Uso:
//   exr_to_hdr <input.exr> <output.hdr>
// ============================================================================

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace
{

struct ExrChannel
{
    std::string name;
    int32_t     pixel_type; // 0 = UINT, 1 = HALF, 2 = FLOAT
    uint8_t     p_linear;
    int32_t     x_sampling;
    int32_t     y_sampling;
};

inline uint16_t ReadU16LE(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline int32_t ReadI32LE(const uint8_t* p)
{
    uint32_t v = static_cast<uint32_t>(p[0])
               | (static_cast<uint32_t>(p[1]) << 8)
               | (static_cast<uint32_t>(p[2]) << 16)
               | (static_cast<uint32_t>(p[3]) << 24);
    int32_t out = 0;
    std::memcpy(&out, &v, sizeof(out));
    return out;
}

inline uint32_t ReadU32LE(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t ReadU64LE(const uint8_t* p)
{
    uint64_t lo = ReadU32LE(p);
    uint64_t hi = ReadU32LE(p + 4);
    return lo | (hi << 32);
}

inline float HalfToFloat(uint16_t h)
{
    uint32_t sign = (static_cast<uint32_t>(h & 0x8000u)) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t fbits = 0;
    if (exp == 0)
    {
        if (mant == 0)
        {
            fbits = sign;
        }
        else
        {
            exp = 127 - 15 + 1;
            while ((mant & 0x0400u) == 0)
            {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            fbits = sign | (exp << 23) | (mant << 13);
        }
    }
    else if (exp == 31)
    {
        fbits = sign | 0x7F800000u | (mant << 13);
    }
    else
    {
        fbits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &fbits, sizeof(f));
    return f;
}

inline float U16PairToFloat(uint16_t lo, uint16_t hi)
{
    uint32_t bits = static_cast<uint32_t>(lo) | (static_cast<uint32_t>(hi) << 16);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

// ----------------------------------------------------------------------------
// OpenEXR PIZ: Huffman + 2D Haar Wavelet + Bitmap LUT
// ----------------------------------------------------------------------------
static const int HUF_ENCBITS = 16;
static const int HUF_DECBITS = 14;
static const int HUF_ENCSIZE = (1 << HUF_ENCBITS) + 1;
static const int HUF_DECSIZE = 1 << HUF_DECBITS;
static const int HUF_DECMASK = HUF_DECSIZE - 1;

static const int SHORT_ZEROCODE_RUN = 59;
static const int LONG_ZEROCODE_RUN  = 63;
static const int SHORTEST_LONG_RUN  = 2;

inline int HufLength(uint64_t code) { return static_cast<int>(code & 63ULL); }
inline uint64_t HufCode(uint64_t code) { return code >> 6; }

inline uint64_t GetBits(int n_bits, uint64_t& c, int& lc, const uint8_t*& ptr, const uint8_t* end)
{
    while (lc < n_bits)
    {
        uint8_t b = (ptr < end) ? (*ptr++) : 0;
        c = (c << 8) | static_cast<uint64_t>(b);
        lc += 8;
    }
    lc -= n_bits;
    return (c >> lc) & ((1ULL << n_bits) - 1ULL);
}

bool HufUnpackEncTable(const uint8_t*& p, const uint8_t* end, uint32_t im, uint32_t iM, std::vector<uint64_t>& hcode)
{
    uint64_t c = 0;
    int lc = 0;
    for (; im <= iM; ++im)
    {
        if (p >= end && lc < 6)
            return false;
        uint64_t l = GetBits(6, c, lc, p, end);
        hcode[im] = l;
        if (l == static_cast<uint64_t>(LONG_ZEROCODE_RUN))
        {
            uint64_t zerun = GetBits(8, c, lc, p, end) + SHORTEST_LONG_RUN;
            if (im + zerun > iM + 1)
                return false;
            while (zerun--)
                hcode[im++] = 0;
            --im;
        }
        else if (l >= static_cast<uint64_t>(SHORT_ZEROCODE_RUN))
        {
            uint64_t zerun = l - SHORT_ZEROCODE_RUN + 2;
            if (im + zerun > iM + 1)
                return false;
            while (zerun--)
                hcode[im++] = 0;
            --im;
        }
    }
    return true;
}

void HufCanonicalCodeTable(std::vector<uint64_t>& hcode)
{
    uint64_t n[59] = {};
    for (int i = 0; i < HUF_ENCSIZE; ++i)
        n[hcode[i]] += 1;

    uint64_t c = 0;
    for (int i = 58; i > 0; --i)
    {
        uint64_t nc = (c + n[i]) >> 1;
        n[i] = c;
        c = nc;
    }

    for (int i = 0; i < HUF_ENCSIZE; ++i)
    {
        int l = static_cast<int>(hcode[i]);
        if (l > 0)
            hcode[i] = static_cast<uint64_t>(l) | (n[l]++ << 6);
    }
}

struct HufDec
{
    int len;
    int lit;
    std::vector<int> p;
    HufDec() : len(0), lit(0) {}
};

bool HufBuildDecTable(const std::vector<uint64_t>& hcode, uint32_t im, uint32_t iM, std::vector<HufDec>& hdec)
{
    hdec.assign(HUF_DECSIZE, HufDec());
    for (uint32_t sym = im; sym <= iM; ++sym)
    {
        uint64_t c = HufCode(hcode[sym]);
        int l = HufLength(hcode[sym]);
        if ((c >> l) != 0)
            return false;

        if (l > HUF_DECBITS)
        {
            HufDec& pl = hdec[c >> (l - HUF_DECBITS)];
            if (pl.len)
                return false;
            pl.p.push_back(static_cast<int>(sym));
        }
        else if (l > 0)
        {
            size_t base = static_cast<size_t>(c << (HUF_DECBITS - l));
            size_t count = static_cast<size_t>(1) << (HUF_DECBITS - l);
            for (size_t j = 0; j < count; ++j)
            {
                HufDec& pl = hdec[base + j];
                if (pl.len || !pl.p.empty())
                    return false;
                pl.len = l;
                pl.lit = static_cast<int>(sym);
            }
        }
    }
    return true;
}

bool HufDecode(
    const std::vector<uint64_t>& hcode,
    const std::vector<HufDec>&   hdec,
    const uint8_t*               in,
    uint32_t                     ni,
    uint32_t                     iM,
    uint32_t                     n_bits,
    uint16_t*                    out,
    size_t                       no
)
{
    uint64_t c = 0;
    int lc = 0;
    const uint8_t* in_end = in + ni;
    uint16_t* out_begin = out;
    uint16_t* out_end = out + no;

    auto emit = [&](int s) -> bool {
        if (s == static_cast<int>(iM))
        {
            if (lc < 8)
            {
                if (in >= in_end) return false;
                c = (c << 8) | static_cast<uint64_t>(*in++);
                lc += 8;
            }
            lc -= 8;
            uint32_t cs = static_cast<uint32_t>((c >> lc) & 0xFFULL);
            if (out - 1 < out_begin || out + cs > out_end)
                return false;
            uint16_t prev = out[-1];
            for (uint32_t k = 0; k < cs; ++k)
                *out++ = prev;
        }
        else
        {
            if (out >= out_end)
                return false;
            *out++ = static_cast<uint16_t>(s);
        }
        return true;
    };

    while (in < in_end)
    {
        c = (c << 8) | static_cast<uint64_t>(*in++);
        lc += 8;

        while (lc >= HUF_DECBITS)
        {
            const HufDec& pl = hdec[(c >> (lc - HUF_DECBITS)) & HUF_DECMASK];
            if (pl.len)
            {
                lc -= pl.len;
                if (!emit(pl.lit)) return false;
            }
            else
            {
                if (pl.p.empty())
                    return false;
                bool found = false;
                for (int sym : pl.p)
                {
                    int l = HufLength(hcode[sym]);
                    while (lc < l && in < in_end)
                    {
                        c = (c << 8) | static_cast<uint64_t>(*in++);
                        lc += 8;
                    }
                    if (lc >= l)
                    {
                        if (HufCode(hcode[sym]) == ((c >> (lc - l)) & ((1ULL << l) - 1ULL)))
                        {
                            lc -= l;
                            if (!emit(sym)) return false;
                            found = true;
                            break;
                        }
                    }
                }
                if (!found)
                    return false;
            }
        }
    }

    // Drena os bits finais dentro do último byte (considerando padding)
    int i_pad = (8 - static_cast<int>(n_bits & 7u)) & 7;
    c >>= i_pad;
    lc -= i_pad;

    while (lc > 0)
    {
        const HufDec& pl = hdec[(c << (HUF_DECBITS - lc)) & HUF_DECMASK];
        if (pl.len)
        {
            if (pl.len > lc)
                return false;
            lc -= pl.len;
            if (!emit(pl.lit)) return false;
        }
        else
        {
            return false;
        }
    }

    return out == out_end;
}

bool HufUncompress(const uint8_t* compressed, uint32_t n_compressed, uint16_t* raw, size_t n_raw)
{
    if (n_raw == 0)
        return true;
    if (n_compressed < 20)
        return false;

    uint32_t im = ReadU32LE(compressed + 0);
    uint32_t iM = ReadU32LE(compressed + 4);
    // compressed + 8 é tableLength (não estritamente necessário, mas validamos)
    uint32_t n_bits = ReadU32LE(compressed + 12);
    if (im >= static_cast<uint32_t>(HUF_ENCSIZE) || iM >= static_cast<uint32_t>(HUF_ENCSIZE))
        return false;

    const uint8_t* ptr = compressed + 20;
    const uint8_t* end = compressed + n_compressed;

    std::vector<uint64_t> hcode(HUF_ENCSIZE, 0);
    if (!HufUnpackEncTable(ptr, end, im, iM, hcode))
        return false;

    HufCanonicalCodeTable(hcode);

    std::vector<HufDec> hdec;
    if (!HufBuildDecTable(hcode, im, iM, hdec))
        return false;

    uint32_t n_bytes = (n_bits + 7u) / 8u;
    if (ptr + n_bytes > end)
        return false;

    return HufDecode(hcode, hdec, ptr, n_bytes, iM, n_bits, raw, n_raw);
}

inline void Wdec14(uint16_t l, uint16_t h, uint16_t& a, uint16_t& b)
{
    int16_t ls = static_cast<int16_t>(l);
    int16_t hs = static_cast<int16_t>(h);
    int hi = hs;
    int ai = ls + (hi & 1) + (hi >> 1);
    int bi = ai - hi;
    a = static_cast<uint16_t>(ai);
    b = static_cast<uint16_t>(bi);
}

inline void Wdec16(uint16_t l, uint16_t h, uint16_t& a, uint16_t& b)
{
    const int A_OFFSET = 1 << 15;
    const int MOD_MASK = (1 << 16) - 1;
    int m  = static_cast<int>(l);
    int d  = static_cast<int>(h);
    int bb = (m - (d >> 1)) & MOD_MASK;
    int aa = (d + bb - A_OFFSET) & MOD_MASK;
    b = static_cast<uint16_t>(bb);
    a = static_cast<uint16_t>(aa);
}

void Wav2Decode(uint16_t* buffer, int nx, int ox, int ny, int oy, uint16_t mx)
{
    bool w14 = (mx < (1u << 14));
    int n = (nx > ny) ? ny : nx;
    int p = 1;
    while (p <= n) p <<= 1;
    p >>= 1;
    int p2 = p;
    p >>= 1;

    while (p >= 1)
    {
        int py = 0;
        int ey = py + oy * (ny - p2);
        int oy1 = oy * p;
        int oy2 = oy * p2;
        int ox1 = ox * p;
        int ox2 = ox * p2;
        uint16_t i00 = 0, i01 = 0, i10 = 0, i11 = 0;

        for (; py <= ey; py += oy2)
        {
            int px = py;
            int ex = py + ox * (nx - p2);

            for (; px <= ex; px += ox2)
            {
                int p01 = px + ox1;
                int p10 = px + oy1;
                int p11 = p10 + ox1;

                if (w14)
                {
                    Wdec14(buffer[px],  buffer[p10], i00, i10);
                    Wdec14(buffer[p01], buffer[p11], i01, i11);
                    Wdec14(i00, i01, buffer[px],  buffer[p01]);
                    Wdec14(i10, i11, buffer[p10], buffer[p11]);
                }
                else
                {
                    Wdec16(buffer[px],  buffer[p10], i00, i10);
                    Wdec16(buffer[p01], buffer[p11], i01, i11);
                    Wdec16(i00, i01, buffer[px],  buffer[p01]);
                    Wdec16(i10, i11, buffer[p10], buffer[p11]);
                }
            }

            if (nx & p)
            {
                int p10 = px + oy1;
                if (w14) Wdec14(buffer[px], buffer[p10], i00, buffer[p10]);
                else     Wdec16(buffer[px], buffer[p10], i00, buffer[p10]);
                buffer[px] = i00;
            }
        }

        if (ny & p)
        {
            int px = py;
            int ex = py + ox * (nx - p2);
            for (; px <= ex; px += ox2)
            {
                int p01 = px + ox1;
                if (w14) Wdec14(buffer[px], buffer[p01], i00, buffer[p01]);
                else     Wdec16(buffer[px], buffer[p01], i00, buffer[p01]);
                buffer[px] = i00;
            }
        }

        p2 = p;
        p >>= 1;
    }
}

void FloatToRgbe(float r, float g, float b, uint8_t rgbe[4])
{
    if (!std::isfinite(r) || r < 0.0f) r = 0.0f;
    if (!std::isfinite(g) || g < 0.0f) g = 0.0f;
    if (!std::isfinite(b) || b < 0.0f) b = 0.0f;

    float v = std::max(r, std::max(g, b));
    if (v < 1e-32f)
    {
        rgbe[0] = rgbe[1] = rgbe[2] = rgbe[3] = 0;
        return;
    }
    int e = 0;
    float m = std::frexp(v, &e) * 256.0f / v;
    rgbe[0] = static_cast<uint8_t>(std::min(255, static_cast<int>(r * m)));
    rgbe[1] = static_cast<uint8_t>(std::min(255, static_cast<int>(g * m)));
    rgbe[2] = static_cast<uint8_t>(std::min(255, static_cast<int>(b * m)));
    rgbe[3] = static_cast<uint8_t>(e + 128);
}

bool WriteHdr(const char* out_path, int width, int height, const std::vector<float>& rgb)
{
    FILE* fp = std::fopen(out_path, "wb");
    if (!fp)
        return false;

    std::fprintf(fp, "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y %d +X %d\n", height, width);

    if (width < 8 || width >= 32768)
    {
        std::vector<uint8_t> row(static_cast<size_t>(width) * 4u);
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 3u;
                FloatToRgbe(rgb[idx + 0], rgb[idx + 1], rgb[idx + 2], &row[static_cast<size_t>(x) * 4u]);
            }
            std::fwrite(row.data(), 1, row.size(), fp);
        }
        std::fclose(fp);
        return true;
    }

    // Codificação padrão Radiance RLE por canal (compatível com stb_image)
    std::vector<uint8_t> ch_buf[4];
    for (int ch = 0; ch < 4; ++ch)
        ch_buf[ch].resize(static_cast<size_t>(width));
    std::vector<uint8_t> out_line;
    out_line.reserve(static_cast<size_t>(width) * 4u + 16u);

    const uint8_t scan_hdr[4] = {
        2,
        2,
        static_cast<uint8_t>((width >> 8) & 0xFF),
        static_cast<uint8_t>(width & 0xFF)
    };

    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 3u;
            uint8_t rgbe[4];
            FloatToRgbe(rgb[idx + 0], rgb[idx + 1], rgb[idx + 2], rgbe);
            ch_buf[0][x] = rgbe[0];
            ch_buf[1][x] = rgbe[1];
            ch_buf[2][x] = rgbe[2];
            ch_buf[3][x] = rgbe[3];
        }

        std::fwrite(scan_hdr, 1, 4, fp);
        out_line.clear();

        for (int ch = 0; ch < 4; ++ch)
        {
            const std::vector<uint8_t>& buf = ch_buf[ch];
            int cur = 0;
            while (cur < width)
            {
                int run_len = 1;
                while (cur + run_len < width && run_len < 127 && buf[cur] == buf[cur + run_len])
                    ++run_len;

                if (run_len >= 4)
                {
                    out_line.push_back(static_cast<uint8_t>(128 + run_len));
                    out_line.push_back(buf[cur]);
                    cur += run_len;
                }
                else
                {
                    int lit_len = 1;
                    while (lit_len < 128 && cur + lit_len < width)
                    {
                        const int pos = cur + lit_len;
                        if (pos + 3 < width &&
                            buf[pos] == buf[pos + 1] &&
                            buf[pos] == buf[pos + 2] &&
                            buf[pos] == buf[pos + 3])
                        {
                            break;
                        }
                        ++lit_len;
                    }
                    out_line.push_back(static_cast<uint8_t>(lit_len));
                    out_line.insert(out_line.end(), buf.begin() + cur, buf.begin() + cur + lit_len);
                    cur += lit_len;
                }
            }
        }
        std::fwrite(out_line.data(), 1, out_line.size(), fp);
    }

    std::fclose(fp);
    return true;
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc != 3)
    {
        std::fprintf(stderr, "Uso: %s <input.exr> <output.hdr>\n", argv[0]);
        return 1;
    }

    std::ifstream ifs(argv[1], std::ios::binary | std::ios::ate);
    if (!ifs)
    {
        std::fprintf(stderr, "ERRO: nao foi possivel abrir %s\n", argv[1]);
        return 1;
    }
    const size_t file_size = static_cast<size_t>(ifs.tellg());
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> file(file_size);
    if (!ifs.read(reinterpret_cast<char*>(file.data()), static_cast<std::streamsize>(file_size)))
    {
        std::fprintf(stderr, "ERRO: falha ao ler %s\n", argv[1]);
        return 1;
    }

    if (file_size < 16 || ReadU32LE(file.data()) != 20000630u)
    {
        std::fprintf(stderr, "ERRO: arquivo nao eh OpenEXR valido.\n");
        return 1;
    }

    uint32_t version_flags = ReadU32LE(file.data() + 4);
    if ((version_flags & 0xFFu) != 2u)
    {
        std::fprintf(stderr, "ERRO: versao OpenEXR nao suportada.\n");
        return 1;
    }

    std::vector<ExrChannel> channels;
    int32_t compression = -1;
    int32_t xMin = 0, yMin = 0, xMax = -1, yMax = -1;

    size_t pos = 8;
    while (pos < file_size && file[pos] != 0)
    {
        std::string name(reinterpret_cast<const char*>(&file[pos]));
        pos += name.size() + 1;
        std::string type(reinterpret_cast<const char*>(&file[pos]));
        pos += type.size() + 1;
        int32_t sz = ReadI32LE(&file[pos]);
        pos += 4;
        const uint8_t* val = &file[pos];
        pos += static_cast<size_t>(sz);

        if (name == "channels")
        {
            size_t cpos = 0;
            while (cpos < static_cast<size_t>(sz) && val[cpos] != 0)
            {
                ExrChannel ch;
                ch.name = std::string(reinterpret_cast<const char*>(&val[cpos]));
                cpos += ch.name.size() + 1;
                ch.pixel_type = ReadI32LE(&val[cpos]);
                ch.p_linear   = val[cpos + 4];
                ch.x_sampling = ReadI32LE(&val[cpos + 8]);
                ch.y_sampling = ReadI32LE(&val[cpos + 12]);
                cpos += 16;
                channels.push_back(ch);
            }
        }
        else if (name == "compression" && sz >= 1)
        {
            compression = static_cast<int32_t>(val[0]);
        }
        else if (name == "dataWindow" && sz == 16)
        {
            xMin = ReadI32LE(val + 0);
            yMin = ReadI32LE(val + 4);
            xMax = ReadI32LE(val + 8);
            yMax = ReadI32LE(val + 12);
        }
    }
    ++pos; // pula terminador nulo do cabeçalho

    const int width  = xMax - xMin + 1;
    const int height = yMax - yMin + 1;
    if (width <= 0 || height <= 0 || channels.empty())
    {
        std::fprintf(stderr, "ERRO: dataWindow ou channels invalidos.\n");
        return 1;
    }
    if (compression != 0 && compression != 4)
    {
        std::fprintf(stderr, "ERRO: compressao %d nao suportada (suporta 0=NONE e 4=PIZ).\n", compression);
        return 1;
    }

    int ch_r = -1, ch_g = -1, ch_b = -1;
    int total_u16_per_pixel = 0;
    std::vector<int> ch_u16_count(channels.size(), 0);
    for (size_t c = 0; c < channels.size(); ++c)
    {
        if (channels[c].name == "R") ch_r = static_cast<int>(c);
        else if (channels[c].name == "G") ch_g = static_cast<int>(c);
        else if (channels[c].name == "B") ch_b = static_cast<int>(c);
        if (channels[c].pixel_type == 1)      ch_u16_count[c] = 1;
        else if (channels[c].pixel_type == 2) ch_u16_count[c] = 2;
        else
        {
            std::fprintf(stderr, "ERRO: pixel_type %d nao suportado.\n", channels[c].pixel_type);
            return 1;
        }
        total_u16_per_pixel += ch_u16_count[c];
    }
    if (ch_r < 0 || ch_g < 0 || ch_b < 0)
    {
        std::fprintf(stderr, "ERRO: canais R/G/B nao encontrados.\n");
        return 1;
    }

    const int lines_per_block = (compression == 4) ? 32 : 1;
    const int num_chunks      = (height + lines_per_block - 1) / lines_per_block;

    std::vector<uint64_t> offsets(static_cast<size_t>(num_chunks));
    for (int i = 0; i < num_chunks; ++i)
    {
        offsets[i] = ReadU64LE(&file[pos + static_cast<size_t>(i) * 8u]);
    }

    std::vector<float> rgb(static_cast<size_t>(width) * static_cast<size_t>(height) * 3u, 0.0f);
    std::vector<uint16_t> chunk_u16;
    std::vector<uint16_t> lut(65536, 0);
    uint8_t bitmap[8192];

    for (int ci = 0; ci < num_chunks; ++ci)
    {
        const uint8_t* cp = &file[offsets[ci]];
        int32_t chunk_y     = ReadI32LE(cp + 0);
        int32_t packed_size = ReadI32LE(cp + 4);
        const uint8_t* payload = cp + 8;

        int y0 = chunk_y - yMin;
        int ny = std::min(lines_per_block, height - y0);
        size_t num_u16 = static_cast<size_t>(ny) * static_cast<size_t>(width) * static_cast<size_t>(total_u16_per_pixel);
        chunk_u16.resize(num_u16);

        if (compression == 0 || static_cast<size_t>(packed_size) == num_u16 * 2u)
        {
            // Scanlines intercaladas por canal no formato nativo sem compressão
            size_t p_idx = 0;
            for (int y = 0; y < ny; ++y)
            {
                for (size_t c = 0; c < channels.size(); ++c)
                {
                    int n16 = ch_u16_count[c];
                    for (int x = 0; x < width; ++x)
                    {
                        for (int s = 0; s < n16; ++s)
                        {
                            chunk_u16[(static_cast<size_t>(c) * ny * width + y * width + x) * 1u] = 0; // unused branch below
                        }
                    }
                }
            }
            // Copia direta linha-a-linha para o buffer RGB
            size_t byte_off = 0;
            for (int y = 0; y < ny; ++y)
            {
                std::vector<float> ch_vals(channels.size() * static_cast<size_t>(width), 0.0f);
                for (size_t c = 0; c < channels.size(); ++c)
                {
                    int n16 = ch_u16_count[c];
                    for (int x = 0; x < width; ++x)
                    {
                        float val_f = 0.0f;
                        if (n16 == 1)
                            val_f = HalfToFloat(ReadU16LE(payload + byte_off));
                        else
                            val_f = U16PairToFloat(ReadU16LE(payload + byte_off), ReadU16LE(payload + byte_off + 2));
                        byte_off += static_cast<size_t>(n16) * 2u;
                        ch_vals[c * static_cast<size_t>(width) + static_cast<size_t>(x)] = val_f;
                    }
                }
                for (int x = 0; x < width; ++x)
                {
                    size_t dst = (static_cast<size_t>(y0 + y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 3u;
                    rgb[dst + 0] = std::max(0.0f, ch_vals[static_cast<size_t>(ch_r) * width + x]);
                    rgb[dst + 1] = std::max(0.0f, ch_vals[static_cast<size_t>(ch_g) * width + x]);
                    rgb[dst + 2] = std::max(0.0f, ch_vals[static_cast<size_t>(ch_b) * width + x]);
                }
            }
            (void)p_idx;
            continue;
        }

        // PIZ decompression
        uint16_t min_nz = ReadU16LE(payload + 0);
        uint16_t max_nz = ReadU16LE(payload + 2);
        const uint8_t* p = payload + 4;

        std::memset(bitmap, 0, sizeof(bitmap));
        if (min_nz <= max_nz)
        {
            if (max_nz >= 8192)
            {
                std::fprintf(stderr, "ERRO: bitmap range invalido no chunk %d.\n", ci);
                return 1;
            }
            size_t b_len = static_cast<size_t>(max_nz - min_nz + 1);
            std::memcpy(bitmap + min_nz, p, b_len);
            p += b_len;
        }

        // reverseLutFromBitmap
        lut[0] = 0;
        int k = 1;
        for (int i = 1; i < 65536; ++i)
        {
            if (bitmap[i >> 3] & (1 << (i & 7)))
                lut[k++] = static_cast<uint16_t>(i);
        }
        uint16_t max_val = static_cast<uint16_t>(k - 1);

        uint32_t huf_len = ReadU32LE(p);
        p += 4;
        if (!HufUncompress(p, huf_len, chunk_u16.data(), num_u16))
        {
            std::fprintf(stderr, "ERRO: HufUncompress falhou no chunk %d (y=%d).\n", ci, chunk_y);
            return 1;
        }

        // Wavelet 2D inversa por canal (layout planar por canal no bloco PIZ)
        std::vector<size_t> ch_offset(channels.size(), 0);
        size_t cur_off = 0;
        for (size_t c = 0; c < channels.size(); ++c)
        {
            ch_offset[c] = cur_off;
            int n16 = ch_u16_count[c];
            for (int s = 0; s < n16; ++s)
                Wav2Decode(chunk_u16.data() + cur_off + s, width, n16, ny, width * n16, max_val);
            cur_off += static_cast<size_t>(ny) * static_cast<size_t>(width) * static_cast<size_t>(n16);
        }

        // applyLut
        for (size_t i = 0; i < num_u16; ++i)
            chunk_u16[i] = lut[chunk_u16[i]];

        auto sample_ch = [&](int c, int y, int x) -> float {
            size_t base = ch_offset[c] + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * static_cast<size_t>(ch_u16_count[c]);
            float v = (ch_u16_count[c] == 1)
                ? HalfToFloat(chunk_u16[base])
                : U16PairToFloat(chunk_u16[base], chunk_u16[base + 1]);
            return (std::isfinite(v) && v > 0.0f) ? v : 0.0f;
        };

        for (int y = 0; y < ny; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                size_t dst = (static_cast<size_t>(y0 + y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 3u;
                rgb[dst + 0] = sample_ch(ch_r, y, x);
                rgb[dst + 1] = sample_ch(ch_g, y, x);
                rgb[dst + 2] = sample_ch(ch_b, y, x);
            }
        }
    }

    if (!WriteHdr(argv[2], width, height, rgb))
    {
        std::fprintf(stderr, "ERRO: falha ao gravar %s\n", argv[2]);
        return 1;
    }

    // Estatísticas do hemisfério superior para diagnóstico
    std::vector<float> lums;
    lums.reserve(static_cast<size_t>(width) * static_cast<size_t>(height / 2));
    float max_lum = 0.0f;
    int max_x = 0, max_y = 0;
    for (int y = 0; y < height / 2; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 3u;
            float lum = 0.2126f * rgb[idx + 0] + 0.7152f * rgb[idx + 1] + 0.0722f * rgb[idx + 2];
            lums.push_back(lum);
            if (lum > max_lum)
            {
                max_lum = lum;
                max_x = x;
                max_y = y;
            }
        }
    }
    std::sort(lums.begin(), lums.end());
    float p50 = lums[lums.size() / 2];
    float p90 = lums[(lums.size() * 90) / 100];
    float p99 = lums[(lums.size() * 99) / 100];
    std::printf("OK %s (%dx%d): p50=%.4f p90=%.4f p99=%.4f max=%.2f at u=%.3f v=%.3f\n",
                argv[2], width, height, p50, p90, p99, max_lum,
                static_cast<float>(max_x) / width, static_cast<float>(max_y) / height);
    return 0;
}
