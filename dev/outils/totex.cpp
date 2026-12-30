// totex <n.png> <c.png> <sortie.tex> : textures d'une matiere, compressees une fois pour toutes, avec leurs niveaux de detail
// En-tete : "AMT1", taille, niveaux, 0. Puis, pour chaque niveau : normale xy (BC5), hauteur (BC4), couleur + rugosite (BC7)
#include "bc7enc.h"
#include "bc7decomp.h"
#include "rgbcx.h"
#include "lodepng.h"
#include <vector>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <algorithm>
typedef std::vector<unsigned char> Px;
static Px half(const Px& p, unsigned s) {
    unsigned n = s / 2; Px q(n * n * 4);
    for (unsigned y = 0; y < n; ++y) for (unsigned x = 0; x < n; ++x) for (int k = 0; k < 4; ++k)
        q[(y*n+x)*4+k] = (p[(2*y*s+2*x)*4+k] + p[(2*y*s+2*x+1)*4+k] + p[((2*y+1)*s+2*x)*4+k] + p[((2*y+1)*s+2*x+1)*4+k] + 2) / 4;
    return q;
}
static void cut(const Px& p, unsigned s, unsigned bx, unsigned by, unsigned char* b) {
    for (unsigned y = 0; y < 4; ++y) for (unsigned x = 0; x < 4; ++x) memcpy(b + (y*4+x)*4, &p[(std::min(by+y, s-1)*s + std::min(bx+x, s-1))*4], 4);
}
int main(int c, char** v) {
    if (c < 4) return 1;
    Px n, k; unsigned w, h, w2, h2;
    if (lodepng::decode(n, w, h, v[1]) || lodepng::decode(k, w2, h2, v[2]) || w != h || w2 != w || h2 != h) return 2;
    bc7enc_compress_block_init(); rgbcx::init();
    bc7enc_compress_block_params p; bc7enc_compress_block_params_init(&p); bc7enc_compress_block_params_init_linear_weights(&p);
    p.m_uber_level = 4; p.m_max_partitions = 64;
    FILE* f = fopen(v[3], "wb"); if (!f) return 3;
    unsigned lv = 0; for (unsigned s = w; s; s >>= 1) ++lv;
    unsigned hd[4] = { 0x31544D41u, w, lv, 0 }; fwrite(hd, 4, 4, f);
    double e[7] = {};
    for (unsigned s = w, l = 0; s; s >>= 1, ++l) {
        for (int m = 0; m < 3; ++m) for (unsigned by = 0; by < s; by += 4) for (unsigned bx = 0; bx < s; bx += 4) {
            unsigned char b[64], o[16], d[64] = {};
            cut(m < 2 ? n : k, s, bx, by, b);
            if (m == 0)      { rgbcx::encode_bc5_hq(o, b, 0, 1, 4); fwrite(o, 1, 16, f); if (!l) { rgbcx::unpack_bc4(o, d, 4); rgbcx::unpack_bc4(o + 8, d + 1, 4); for (int i = 0; i < 16; ++i) for (int q = 0; q < 2; ++q) { double x = double(b[i*4+q]) - d[i*4+q]; e[q] += x*x; } } }
            else if (m == 1) { rgbcx::encode_bc4_hq(o, b + 3, 4); fwrite(o, 1, 8, f); if (!l) { rgbcx::unpack_bc4(o, d, 4); for (int i = 0; i < 16; ++i) { double x = double(b[i*4+3]) - d[i*4]; e[2] += x*x; } } }
            else             { bc7enc_compress_block(o, b, &p); fwrite(o, 1, 16, f); if (!l) { bc7decomp::unpack_bc7(o, (bc7decomp::color_rgba*)d); for (int i = 0; i < 16; ++i) for (int q = 0; q < 4; ++q) { double x = double(b[i*4+q]) - d[i*4+q]; e[3+q] += x*x; } } }
        }
        if (s > 1) { n = half(n, s); k = half(k, s); }
    }
    fclose(f);
    printf("%s", v[3]); for (double x : e) printf(" %.1f", x > 0 ? 10 * log10(65025.0 / (x / (double(w) * w))) : 99.0); puts(" dB (nx ny hauteur | r v b rugosite)");
}
