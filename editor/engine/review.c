// review.c: games have authors, changes are proposals, admins review them (review.h). Replay's runtime/review.lua for
// worlds as folders; Ed25519 and SHA-512: Monocypher's (editor/engine/3rd/monocypher, CC0 / BSD-2).
#include "review.h"
#include "value.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Monocypher, inside: each file's own names given a prefix (a unity build: they'd meet the others')
#include "3rd/monocypher/monocypher.h"
#include "3rd/monocypher/monocypher-ed25519.h"
#define A mc1_A
#define A2 mc1_A2
#define D2 mc1_D2
#define L mc1_L
#define add_xl mc1_add_xl
#define b_comb_high mc1_b_comb_high
#define b_comb_low mc1_b_comb_low
#define b_window mc1_b_window
#define blake2b_compress mc1_blake2b_compress
#define blake_update_32 mc1_blake_update_32
#define blake_update_32_buf mc1_blake_update_32_buf
#define blk mc1_blk
#define chacha20_constant mc1_chacha20_constant
#define chacha20_rounds mc1_chacha20_rounds
#define copy_block mc1_copy_block
#define d mc1_d
#define extended_hash mc1_extended_hash
#define fe mc1_fe
#define fe_0 mc1_fe_0
#define fe_1 mc1_fe_1
#define fe_add mc1_fe_add
#define fe_ccopy mc1_fe_ccopy
#define fe_copy mc1_fe_copy
#define fe_cswap mc1_fe_cswap
#define fe_frombytes mc1_fe_frombytes
#define fe_frombytes_mask mc1_fe_frombytes_mask
#define fe_invert mc1_fe_invert
#define fe_isequal mc1_fe_isequal
#define fe_isodd mc1_fe_isodd
#define fe_mul mc1_fe_mul
#define fe_mul_small mc1_fe_mul_small
#define fe_neg mc1_fe_neg
#define fe_one mc1_fe_one
#define fe_sq mc1_fe_sq
#define fe_sub mc1_fe_sub
#define fe_tobytes mc1_fe_tobytes
#define g_rounds mc1_g_rounds
#define gap mc1_gap
#define ge mc1_ge
#define ge_add mc1_ge_add
#define ge_cache mc1_ge_cache
#define ge_cached mc1_ge_cached
#define ge_double mc1_ge_double
#define ge_frombytes_neg_vartime mc1_ge_frombytes_neg_vartime
#define ge_madd mc1_ge_madd
#define ge_msub mc1_ge_msub
#define ge_precomp mc1_ge_precomp
#define ge_scalarmult_base mc1_ge_scalarmult_base
#define ge_sub mc1_ge_sub
#define ge_tobytes mc1_ge_tobytes
#define ge_zero mc1_ge_zero
#define hash_reduce mc1_hash_reduce
#define invsqrt mc1_invsqrt
#define is_above_l mc1_is_above_l
#define iv mc1_iv
#define load24_le mc1_load24_le
#define load32_le mc1_load32_le
#define load32_le_buf mc1_load32_le_buf
#define load64_le mc1_load64_le
#define load64_le_buf mc1_load64_le_buf
#define lock_auth mc1_lock_auth
#define lookup_add mc1_lookup_add
#define lop_x mc1_lop_x
#define lop_y mc1_lop_y
#define mod_l mc1_mod_l
#define multiply mc1_multiply
#define neq0 mc1_neq0
#define poly_blocks mc1_poly_blocks
#define redc mc1_redc
#define remove_l mc1_remove_l
#define rotl32 mc1_rotl32
#define rotr64 mc1_rotr64
#define scalar_bit mc1_scalar_bit
#define scalarmult mc1_scalarmult
#define select_lop mc1_select_lop
#define slide_ctx mc1_slide_ctx
#define slide_init mc1_slide_init
#define slide_step mc1_slide_step
#define sqrtm1 mc1_sqrtm1
#define store32_le mc1_store32_le
#define store32_le_buf mc1_store32_le_buf
#define store64_le mc1_store64_le
#define store64_le_buf mc1_store64_le_buf
#define ufactor mc1_ufactor
#define x16 mc1_x16
#define x32 mc1_x32
#define x64 mc1_x64
#define xor_block mc1_xor_block
#define zero mc1_zero
#include "3rd/monocypher/monocypher.c"
#undef A
#undef A2
#undef D2
#undef L
#undef add_xl
#undef b_comb_high
#undef b_comb_low
#undef b_window
#undef blake2b_compress
#undef blake_update_32
#undef blake_update_32_buf
#undef blk
#undef chacha20_constant
#undef chacha20_rounds
#undef copy_block
#undef d
#undef extended_hash
#undef fe
#undef fe_0
#undef fe_1
#undef fe_add
#undef fe_ccopy
#undef fe_copy
#undef fe_cswap
#undef fe_frombytes
#undef fe_frombytes_mask
#undef fe_invert
#undef fe_isequal
#undef fe_isodd
#undef fe_mul
#undef fe_mul_small
#undef fe_neg
#undef fe_one
#undef fe_sq
#undef fe_sub
#undef fe_tobytes
#undef g_rounds
#undef gap
#undef ge
#undef ge_add
#undef ge_cache
#undef ge_cached
#undef ge_double
#undef ge_frombytes_neg_vartime
#undef ge_madd
#undef ge_msub
#undef ge_precomp
#undef ge_scalarmult_base
#undef ge_sub
#undef ge_tobytes
#undef ge_zero
#undef hash_reduce
#undef invsqrt
#undef is_above_l
#undef iv
#undef load24_le
#undef load32_le
#undef load32_le_buf
#undef load64_le
#undef load64_le_buf
#undef lock_auth
#undef lookup_add
#undef lop_x
#undef lop_y
#undef mod_l
#undef multiply
#undef neq0
#undef poly_blocks
#undef redc
#undef remove_l
#undef rotl32
#undef rotr64
#undef scalar_bit
#undef scalarmult
#undef select_lop
#undef slide_ctx
#undef slide_init
#undef slide_step
#undef sqrtm1
#undef store32_le
#undef store32_le_buf
#undef store64_le
#undef store64_le_buf
#undef ufactor
#undef x16
#undef x32
#undef x64
#undef xor_block
#undef zero
#undef BLAKE2_G
#undef BLAKE2_ROUND
#undef B_W_WIDTH
#undef COPY
#undef FE_CARRY
#undef FOR
#undef FOR_T
#undef G
#undef LSB
#undef MAX
#undef MIN
#undef P_W_SIZE
#undef P_W_WIDTH
#undef QUARTERROUND
#undef ROUND
#undef WIPE_BUFFER
#undef WIPE_CTX
#undef ZERO
#define K mc2_K
#define align mc2_align
#define big_sigma0 mc2_big_sigma0
#define big_sigma1 mc2_big_sigma1
#define ch mc2_ch
#define domain mc2_domain
#define ed25519_dom_sign mc2_ed25519_dom_sign
#define hash_reduce mc2_hash_reduce
#define lit_sigma0 mc2_lit_sigma0
#define lit_sigma1 mc2_lit_sigma1
#define load64_be mc2_load64_be
#define load64_be_buf mc2_load64_be_buf
#define maj mc2_maj
#define rot mc2_rot
#define sha512_compress mc2_sha512_compress
#define sha512_incr mc2_sha512_incr
#define sha512_set_input mc2_sha512_set_input
#define store64_be mc2_store64_be
#include "3rd/monocypher/monocypher-ed25519.c"
#undef K
#undef align
#undef big_sigma0
#undef big_sigma1
#undef ch
#undef domain
#undef ed25519_dom_sign
#undef hash_reduce
#undef lit_sigma0
#undef lit_sigma1
#undef load64_be
#undef load64_be_buf
#undef maj
#undef rot
#undef sha512_compress
#undef sha512_incr
#undef sha512_set_input
#undef store64_be
#undef COPY
#undef FOR
#undef MIN
#undef WIPE_BUFFER
#undef WIPE_CTX
#undef ZERO

// ---- small things: hex, base64, files ----------------------------------------------------------------------------

static void rv__hex(const uint8_t *b, int n, char *out) { static const char *H = "0123456789abcdef"; for (int i = 0; i < n; i++) { out[i * 2] = H[b[i] >> 4]; out[i * 2 + 1] = H[b[i] & 15]; } out[n * 2] = 0; }
static bool rv__unhex(const char *s, uint8_t *b, int n) {
    if (!s || (int)strlen(s) != n * 2) return false;
    for (int i = 0; i < n; i++) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            char c = s[i * 2 + k];
            v = v * 16 + (c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1000);
        }
        if (v < 0) return false;
        b[i] = (uint8_t)v;
    }
    return true;
}
static void rv__nhash(const char *s, char out[33]) {   // a note's hash: the first 32 hex digits of its SHA-512
    uint8_t h[64];
    crypto_sha512(h, (const uint8_t *)(s ? s : ""), s ? strlen(s) : 0);
    rv__hex(h, 16, out);
}
static char *rv__b64(const uint8_t *b, size_t n) {
    static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *o = malloc((n + 2) / 3 * 4 + 1), *p = o;
    if (!o) return NULL;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)b[i] << 16 | (i + 1 < n ? (uint32_t)b[i + 1] << 8 : 0) | (i + 2 < n ? b[i + 2] : 0);
        *p++ = T[v >> 18 & 63]; *p++ = T[v >> 12 & 63];
        *p++ = i + 1 < n ? T[v >> 6 & 63] : '=';
        *p++ = i + 2 < n ? T[v & 63] : '=';
    }
    *p = 0;
    return o;
}
static uint8_t *rv__unb64(const char *s, size_t *n) {
    size_t l = strlen(s);
    uint8_t *o = malloc(l / 4 * 3 + 3);
    if (!o) return NULL;
    size_t k = 0;
    uint32_t v = 0;
    int bits = 0;
    for (size_t i = 0; i < l; i++) {
        char c = s[i];
        int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (d < 0) continue;
        v = v << 6 | (uint32_t)d; bits += 6;
        if (bits >= 8) { bits -= 8; o[k++] = (uint8_t)(v >> bits); }
    }
    *n = k;
    return o;
}
static void rv__beside_exe(const char *name, char *out, int cap) { const char *b = SDL_GetBasePath(); SDL_snprintf(out, cap, "%s%s", b ? b : "", name); }
static bool rv__write(const char *path, const void *data, size_t n) {   // (its folders made)
    char dir[1400];
    SDL_strlcpy(dir, path, sizeof dir);
    for (char *p = dir + 1; *p; p++) if (*p == '/' || *p == '\\') { char c = *p; *p = 0; SDL_CreateDirectory(dir); *p = c; }
    SDL_IOStream *f = SDL_IOFromFile(path, "wb");
    if (!f) return false;
    bool ok = SDL_WriteIO(f, data, n) == n;
    return SDL_CloseIO(f) && ok;
}

typedef struct rv_files { char **path; int n, cap; } rv_files;   // a world's files: their paths from it, '/' between, sorted
typedef struct { rv_files *fs; char base[1400]; int baselen; } rv__walk;
static SDL_EnumerationResult SDLCALL rv__enum(void *ud, const char *dir, const char *name) {
    rv__walk *w = ud;
    if (name[0] == '.') return SDL_ENUM_CONTINUE;   // (hidden: .build, .git...)
    char full[1600];
    SDL_snprintf(full, sizeof full, "%s%s", dir, name);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(full, &info)) return SDL_ENUM_CONTINUE;
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        char sub[1610];
        SDL_snprintf(sub, sizeof sub, "%s/", full);
        SDL_EnumerateDirectory(sub, rv__enum, w);
    } else if (info.type == SDL_PATHTYPE_FILE) {
        if (w->fs->n == w->fs->cap) { w->fs->cap = w->fs->cap ? w->fs->cap * 2 : 64; w->fs->path = realloc(w->fs->path, sizeof(char *) * (size_t)w->fs->cap); }
        char *rel = SDL_strdup(full + w->baselen);
        for (char *p = rel; *p; p++) if (*p == '\\') *p = '/';
        w->fs->path[w->fs->n++] = rel;
    }
    return SDL_ENUM_CONTINUE;
}
static int rv__cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void rv__list(const char *dir, rv_files *fs) {
    memset(fs, 0, sizeof *fs);
    rv__walk w = { fs, "", 0 };
    SDL_snprintf(w.base, sizeof w.base, "%s/", dir);
    w.baselen = (int)strlen(w.base);
    SDL_EnumerateDirectory(w.base, rv__enum, &w);
    if (fs->n > 1) qsort(fs->path, (size_t)fs->n, sizeof *fs->path, rv__cmp);
}
static void rv__free(rv_files *fs) { for (int i = 0; i < fs->n; i++) SDL_free(fs->path[i]); free(fs->path); memset(fs, 0, sizeof *fs); }
static int rv__find(const rv_files *fs, const char *p) { for (int i = 0; i < fs->n; i++) if (!strcmp(fs->path[i], p)) return i; return -1; }
static void *rv__load(const char *dir, const char *rel, size_t *n) {
    char f[1600];
    SDL_snprintf(f, sizeof f, "%s/%s", dir, rel);
    return SDL_LoadFile(f, n);
}

// ---- versions ------------------------------------------------------------------------------------------------------

static void rv__hash_add(crypto_sha512_ctx *c, const char *rel, const uint8_t *d, size_t n) {
    crypto_sha512_update(c, (const uint8_t *)rel, strlen(rel) + 1);   // (its path, its NUL)
    size_t a = 0;                         // (CR LF read as LF: the same on Windows as elsewhere)
    for (size_t i = 0; i < n; i++) if (d[i] == '\r' && i + 1 < n && d[i + 1] == '\n') { crypto_sha512_update(c, d + a, i - a); a = i + 1; }
    crypto_sha512_update(c, d + a, n - a);
    crypto_sha512_update(c, (const uint8_t *)"\n\0", 2);
}
static void rv__hash_end(crypto_sha512_ctx *c, char out[33]) { uint8_t h[64]; crypto_sha512_final(c, h); rv__hex(h, 16, out); }

bool review_version(const char *world_dir, char out[33], int *nfiles) {
    rv_files fs;
    rv__list(world_dir, &fs);
    crypto_sha512_ctx c;
    crypto_sha512_init(&c);
    for (int i = 0; i < fs.n; i++) {
        size_t n = 0;
        uint8_t *d = rv__load(world_dir, fs.path[i], &n);
        rv__hash_add(&c, fs.path[i], d ? d : (const uint8_t *)"", d ? n : 0);
        SDL_free(d);
    }
    rv__hash_end(&c, out);
    if (nfiles) *nfiles = fs.n;
    rv__free(&fs);
    return true;
}

// ---- keys, admins --------------------------------------------------------------------------------------------------

static bool rv__seed(uint8_t seed[32]) {   // from the key file
    char path[1200];
    rv__beside_exe("replay.key", path, sizeof path);
    char *t = SDL_LoadFile(path, NULL);
    if (!t) return false;
    char hex[65] = { 0 };
    int k = 0;
    for (char *p = t; *p && k < 64; p++) if ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F')) hex[k++] = *p;
    SDL_free(t);
    return k == 64 && rv__unhex(hex, seed, 32);
}
static bool rv__keys(uint8_t sk[64], uint8_t pk[32]) {
    uint8_t seed[32];
    if (!rv__seed(seed)) return false;
    crypto_ed25519_key_pair(sk, pk, seed);   // (it wipes the seed)
    return true;
}
bool review_key(char pk_hex[65]) {
    uint8_t sk[64], pk[32];
    if (!rv__keys(sk, pk)) return false;
    crypto_wipe(sk, sizeof sk);
    rv__hex(pk, 32, pk_hex);
    return true;
}
static bool rv__random(uint8_t *b, size_t n) {   // the system's random: a key's seed
#ifdef _WIN32
    SDL_SharedObject *dll = SDL_LoadObject("advapi32.dll");   // (RtlGenRandom, as SystemFunction036)
    typedef unsigned char (__stdcall *gen_fn)(void *, unsigned long);
    gen_fn gen = dll ? (gen_fn)SDL_LoadFunction(dll, "SystemFunction036") : NULL;
    bool ok = gen && gen(b, (unsigned long)n);
    if (dll) SDL_UnloadObject(dll);
    return ok;
#else
    SDL_IOStream *f = SDL_IOFromFile("/dev/urandom", "rb");
    if (!f) return false;
    bool ok = SDL_ReadIO(f, b, n) == n;
    SDL_CloseIO(f);
    return ok;
#endif
}
bool review_make_key(char pk_hex[65], char *err, int errcap) {
    char path[1200];
    rv__beside_exe("replay.key", path, sizeof path);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(path, &info)) { SDL_snprintf(err, errcap, "replay.key is there already (your key)"); return false; }
    uint8_t seed[32];
    if (!rv__random(seed, 32)) { SDL_snprintf(err, errcap, "no random numbers from the system"); return false; }
    char hex[65], text[200];
    rv__hex(seed, 32, hex);
    crypto_wipe(seed, sizeof seed);
    SDL_snprintf(text, sizeof text, "%s\n# your key's seed (Ed25519): keep it, share it with nobody; your public key is what others see\n", hex);
    bool ok = rv__write(path, text, strlen(text));
    crypto_wipe(hex, sizeof hex);
    crypto_wipe(text, sizeof text);
    if (!ok) { SDL_snprintf(err, errcap, "can't write %s", path); return false; }
    return review_key(pk_hex);
}
bool review_is_admin(const char *pk_hex) {
    if (!pk_hex || strlen(pk_hex) != 64) return false;
    char path[1200];
    rv__beside_exe("admins.txt", path, sizeof path);
    char *t = SDL_LoadFile(path, NULL);
    const char *env = SDL_getenv("REPLAY_ADMINS");
    bool yes = false;
    for (int k = 0; k < 2 && !yes; k++) {
        const char *s = k ? env : t;
        if (!s) continue;
        for (const char *p = s; *p && !yes;) {
            while (*p && !((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F'))) { if (*p == '#') while (*p && *p != '\n') p++; else p++; }
            const char *a = p;
            while ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') || (*p >= 'A' && *p <= 'F')) p++;
            if (p - a == 64 && !SDL_strncasecmp(a, pk_hex, 64)) yes = true;
        }
    }
    SDL_free(t);
    return yes;
}

// ---- the review folder ---------------------------------------------------------------------------------------------

void review_dir_of(const char *world_dir, char *out, int cap) {
    SDL_strlcpy(out, world_dir, cap);
    size_t l = strlen(out);
    while (l && (out[l - 1] == '/' || out[l - 1] == '\\')) out[--l] = 0;
    SDL_strlcat(out, ".review", cap);
}
static const char *rv__name(const char *world_dir) {
    static char name[256];
    char d[1200];
    SDL_strlcpy(d, world_dir, sizeof d);
    size_t l = strlen(d);
    while (l && (d[l - 1] == '/' || d[l - 1] == '\\')) d[--l] = 0;
    const char *s = strrchr(d, '/'), *b = strrchr(d, '\\');
    if (b > s) s = b;
    SDL_strlcpy(name, s ? s + 1 : d, sizeof name);
    return name;
}
static bool rv__read(const char *path, value *v) {
    char *t = SDL_LoadFile(path, NULL), err[200];
    if (!t) return false;
    bool ok = value_parse(t, v, err, sizeof err) && v->kind == V_OBJ;
    SDL_free(t);
    if (!ok && v->kind != V_NULL) value_free(v);
    return ok;
}
static bool rv__save(const char *path, const value *v, const char *head) {
    char *body = value_write(v);
    size_t n = strlen(head) + strlen(body) + 8;
    char *t = malloc(n);
    SDL_snprintf(t, n, "// %s\n%s\n", head, body);
    bool ok = rv__write(path, t, strlen(t));
    free(t); free(body);
    return ok;
}
static const char *rv__str(const value *o, const char *k) { const value *v = value_get(o, k); return v && v->kind == V_STR ? v->s : ""; }
static void rv__manifest_path(const char *world_dir, char *out, int cap) { char d[1300]; review_dir_of(world_dir, d, sizeof d); SDL_snprintf(out, cap, "%s/game.review", d); }

static bool rv__sign(const char *text, char sig_hex[129], char pk_hex[65]) {
    uint8_t sk[64], pk[32], sig[64];
    if (!rv__keys(sk, pk)) return false;
    crypto_ed25519_sign(sig, sk, (const uint8_t *)text, strlen(text));
    crypto_wipe(sk, sizeof sk);
    rv__hex(sig, 64, sig_hex);
    if (pk_hex) rv__hex(pk, 32, pk_hex);
    return true;
}
static bool rv__check(const char *text, const char *sig_hex, const char *pk_hex) {
    uint8_t sig[64], pk[32];
    if (!rv__unhex(sig_hex, sig, 64) || !rv__unhex(pk_hex, pk, 32)) return false;
    return crypto_ed25519_check(sig, pk, (const uint8_t *)text, strlen(text)) == 0;
}
static void rv__authors_text(const value *m, char *out, int cap) {   // "replay authors <name> <pk>,<pk>..."
    SDL_snprintf(out, cap, "replay authors %s ", rv__str(m, "name"));
    const value *a = value_get(m, "authors");
    for (int i = 0; a && a->kind == V_LIST && i < a->count; i++) {
        if (i) SDL_strlcat(out, ",", cap);
        if (a->items[i].kind == V_STR) SDL_strlcat(out, a->items[i].s, cap);
    }
}
static bool rv__is_author(const value *m, const char *pk) {
    const value *a = value_get(m, "authors");
    for (int i = 0; a && a->kind == V_LIST && i < a->count; i++) if (a->items[i].kind == V_STR && !strcmp(a->items[i].s, pk)) return true;
    return false;
}
bool review_authors_ok(const char *world_dir) {
    char mp[1400], text[2048];
    rv__manifest_path(world_dir, mp, sizeof mp);
    value m;
    if (!rv__read(mp, &m)) return false;
    rv__authors_text(&m, text, sizeof text);
    const value *a = value_get(&m, "authors");
    bool ok = a && a->kind == V_LIST && a->count > 0 && a->items[0].kind == V_STR && rv__check(text, rv__str(&m, "sig"), a->items[0].s);
    value_free(&m);
    return ok;
}

static bool rv__snapshot(const char *world_dir, const char *version, char *err, int errcap) {   // the world's files, as versions/<v>/
    char d[1300], vd[1500];
    review_dir_of(world_dir, d, sizeof d);
    SDL_snprintf(vd, sizeof vd, "%s/versions/%s", d, version);
    rv_files fs;
    rv__list(world_dir, &fs);
    bool ok = true;
    for (int i = 0; i < fs.n && ok; i++) {
        size_t n = 0;
        void *data = rv__load(world_dir, fs.path[i], &n);
        char to[1800];
        SDL_snprintf(to, sizeof to, "%s/%s", vd, fs.path[i]);
        ok = rv__write(to, data ? data : "", data ? n : 0);
        if (!ok) SDL_snprintf(err, errcap, "can't write %s", to);
        SDL_free(data);
    }
    if (!fs.n) SDL_CreateDirectory(vd);
    rv__free(&fs);
    return ok;
}

bool review_author(const char *world_dir, char *err, int errcap) {
    char pk[65], mp[1400];
    if (!review_key(pk)) { SDL_snprintf(err, errcap, "no key yet: Make my key first"); return false; }
    rv__manifest_path(world_dir, mp, sizeof mp);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(mp, &info)) { SDL_snprintf(err, errcap, "it's authored already"); return false; }
    char v[33];
    review_version(world_dir, v, NULL);
    if (!rv__snapshot(world_dir, v, err, errcap)) return false;
    value m = value_obj(), a = value_list(), h = value_list();
    value_set(&m, "name", value_str(rv__name(world_dir)));
    value_push(&a, value_str(pk));
    value_set(&m, "authors", a);
    value_set(&m, "version", value_str(v));
    value_push(&h, value_str(v));
    value_set(&m, "history", h);
    value_set(&m, "need", value_num(1));
    char text[2048], sig[129];
    rv__authors_text(&m, text, sizeof text);
    rv__sign(text, sig, NULL);
    value_set(&m, "sig", value_str(sig));
    bool ok = rv__save(mp, &m, "a world's review (editor/engine/review.h): its authors, the version accepted, its history");
    value_free(&m);
    if (!ok) SDL_snprintf(err, errcap, "can't write %s", mp);
    return ok;
}

char *review_changes(const char *world_dir, int *count) {
    char mp[1400], d[1300], vd[1500];
    if (count) *count = 0;
    rv__manifest_path(world_dir, mp, sizeof mp);
    value m;
    if (!rv__read(mp, &m)) return NULL;
    review_dir_of(world_dir, d, sizeof d);
    SDL_snprintf(vd, sizeof vd, "%s/versions/%s", d, rv__str(&m, "version"));
    value_free(&m);
    rv_files now, then;
    rv__list(world_dir, &now);
    rv__list(vd, &then);
    size_t cap = 256, len = 0;
    char *out = malloc(cap);
    out[0] = 0;
    int n = 0;
    for (int k = 0; k < now.n + then.n; k++) {
        const char *p = k < now.n ? now.path[k] : then.path[k - now.n];
        int a = rv__find(&now, p), b = rv__find(&then, p);
        char mark = 0;
        if (k < now.n) {
            if (b < 0) mark = '+';
            else {
                size_t na = 0, nb = 0;
                void *da = rv__load(world_dir, p, &na), *db = rv__load(vd, p, &nb);
                if (na != nb || (na && memcmp(da, db, na))) mark = '~';
                SDL_free(da); SDL_free(db);
            }
        } else if (a < 0) mark = '-';
        if (!mark) continue;
        size_t need = len + strlen(p) + 4;
        if (need > cap) { cap = need * 2; out = realloc(out, cap); }
        len += (size_t)SDL_snprintf(out + len, cap - len, "%c %s\n", mark, p);
        n++;
    }
    rv__free(&now); rv__free(&then);
    if (count) *count = n;
    if (!n) { free(out); return NULL; }
    return out;
}

bool review_propose(const char *world_dir, const char *note, char *out_file, int outcap, char *err, int errcap) {
    char pk[65], mp[1400], d[1300], vd[1500];
    if (!review_key(pk)) { SDL_snprintf(err, errcap, "no key yet: Make my key first"); return false; }
    rv__manifest_path(world_dir, mp, sizeof mp);
    value m;
    if (!rv__read(mp, &m)) { SDL_snprintf(err, errcap, "not authored yet"); return false; }
    char from[33], to[33];
    SDL_strlcpy(from, rv__str(&m, "version"), sizeof from);
    review_version(world_dir, to, NULL);
    if (!strcmp(from, to)) { value_free(&m); SDL_snprintf(err, errcap, "nothing changed since the version accepted"); return false; }
    review_dir_of(world_dir, d, sizeof d);
    {                                     // (the same proposal again: its file kept, its reviews too)
        char was[1700];
        SDL_PathInfo info;
        SDL_snprintf(was, sizeof was, "%s/proposals/%s-%s.json5", d, from, to);
        if (SDL_GetPathInfo(was, &info)) { value_free(&m); SDL_snprintf(err, errcap, "proposed already (the same changes)"); return false; }
    }
    SDL_snprintf(vd, sizeof vd, "%s/versions/%s", d, from);
    rv_files now, then;
    rv__list(world_dir, &now);
    rv__list(vd, &then);
    value files = value_obj();
    int changed = 0;
    for (int i = 0; i < now.n; i++) {     // (new or changed: their bytes; gone: null)
        size_t na = 0, nb = 0;
        uint8_t *da = rv__load(world_dir, now.path[i], &na), *db = rv__find(&then, now.path[i]) >= 0 ? rv__load(vd, now.path[i], &nb) : NULL;
        if (!db || na != nb || (na && memcmp(da, db, na))) {
            char *b = rv__b64(da ? da : (const uint8_t *)"", da ? na : 0);
            value_set(&files, now.path[i], value_str(b));
            free(b);
            changed++;
        }
        SDL_free(da); SDL_free(db);
    }
    for (int i = 0; i < then.n; i++) if (rv__find(&now, then.path[i]) < 0) { value_set(&files, then.path[i], value_null()); changed++; }
    rv__free(&now); rv__free(&then);
    char nh[33], text[600], sig[129];
    rv__nhash(note, nh);
    SDL_snprintf(text, sizeof text, "replay propose %s %s %s %s", rv__str(&m, "name"), from, to, nh);
    rv__sign(text, sig, NULL);
    value p = value_obj();
    value_set(&p, "name", value_str(rv__str(&m, "name")));
    value_set(&p, "from", value_str(from));
    value_set(&p, "to", value_str(to));
    value_set(&p, "note", value_str(note ? note : ""));
    value_set(&p, "author", value_str(pk));
    value_set(&p, "sig", value_str(sig));
    value_set(&p, "files", files);
    value_set(&p, "reviews", value_list());
    char path[1700];
    SDL_snprintf(path, sizeof path, "%s/proposals/%s-%s.json5", d, from, to);
    bool ok = rv__save(path, &p, "a proposal (editor/engine/review.h): what it changes from the version accepted, signed");
    value_free(&p);
    value_free(&m);
    if (!ok) { SDL_snprintf(err, errcap, "can't write %s", path); return false; }
    if (out_file) SDL_strlcpy(out_file, path, outcap);
    (void)changed;
    return true;
}

static void rv__review_text(const value *p, const char *verdict, const char *note, char *out, int cap) {
    char nh[33];
    rv__nhash(note, nh);
    SDL_snprintf(out, cap, "replay review %s %s %s %s %s", rv__str(p, "name"), rv__str(p, "from"), rv__str(p, "to"), verdict, nh);
}
static bool rv__proposal_sig_ok(const value *p) {
    char nh[33], text[600];
    rv__nhash(rv__str(p, "note"), nh);
    SDL_snprintf(text, sizeof text, "replay propose %s %s %s %s", rv__str(p, "name"), rv__str(p, "from"), rv__str(p, "to"), nh);
    return rv__check(text, rv__str(p, "sig"), rv__str(p, "author"));
}

bool review_status_of(const char *world_dir, const char *proposal, review_status *st) {
    memset(st, 0, sizeof *st);
    char mp[1400];
    rv__manifest_path(world_dir, mp, sizeof mp);
    value m, p;
    if (!rv__read(mp, &m)) return false;
    if (!rv__read(proposal, &p)) { value_free(&m); return false; }
    char me[65] = { 0 };
    bool has_key = review_key(me);
    st->sig_ok = rv__proposal_sig_ok(&p);
    st->mine = has_key && !strcmp(me, rv__str(&p, "author"));
    st->from_here = !strcmp(rv__str(&p, "from"), rv__str(&m, "version"));
    const value *rs = value_get(&p, "reviews");
    bool reviewed = false;
    for (int i = 0; rs && rs->kind == V_LIST && i < rs->count; i++) {
        const value *r = &rs->items[i];
        const char *by = rv__str(r, "by"), *verdict = rv__str(r, "verdict");
        char text[600];
        rv__review_text(&p, verdict, rv__str(r, "note"), text, sizeof text);
        if (!rv__check(text, rv__str(r, "sig"), by) || !review_is_admin(by) || rv__is_author(&m, by)) continue;   // (an admin's, not an author's)
        if (!strcmp(verdict, "accept")) st->accepts++;
        else if (!strcmp(verdict, "reject")) st->rejects++;
        if (has_key && !strcmp(by, me)) reviewed = true;
    }
    const value *need = value_get(&m, "need");
    int nd = need && need->kind == V_NUM && need->n >= 1 ? (int)need->n : 1;
    st->accepted = st->sig_ok && st->accepts >= nd;
    st->rejected = !st->accepted && st->rejects > 0;
    st->can_review = has_key && review_is_admin(me) && !rv__is_author(&m, me) && !reviewed && st->sig_ok;
    value_free(&p); value_free(&m);
    return true;
}

bool review_review(const char *world_dir, const char *proposal, bool accept, const char *note, char *err, int errcap) {
    review_status st;
    if (!review_status_of(world_dir, proposal, &st)) { SDL_snprintf(err, errcap, "can't read it"); return false; }
    if (!st.can_review) { SDL_snprintf(err, errcap, "only an admin who isn't one of its authors, once: %s", st.sig_ok ? "not you" : "its signature isn't good"); return false; }
    value p;
    if (!rv__read(proposal, &p)) { SDL_snprintf(err, errcap, "can't read it"); return false; }
    const char *verdict = accept ? "accept" : "reject";
    char text[600], sig[129], pk[65];
    rv__review_text(&p, verdict, note, text, sizeof text);
    rv__sign(text, sig, pk);
    value r = value_obj();
    value_set(&r, "by", value_str(pk));
    value_set(&r, "verdict", value_str(verdict));
    value_set(&r, "note", value_str(note ? note : ""));
    value_set(&r, "sig", value_str(sig));
    value *rs = (value *)value_get(&p, "reviews");
    if (!rs || rs->kind != V_LIST) { value_set(&p, "reviews", value_list()); rs = (value *)value_get(&p, "reviews"); }
    value_push(rs, r);
    bool ok = rv__save(proposal, &p, "a proposal (editor/engine/review.h): what it changes from the version accepted, signed");
    value_free(&p);
    if (!ok) SDL_snprintf(err, errcap, "can't write %s", proposal);
    return ok;
}

bool review_update(const char *world_dir, char *err, int errcap) {
    char mp[1400], d[1300];
    rv__manifest_path(world_dir, mp, sizeof mp);
    value m;
    if (!rv__read(mp, &m)) { SDL_snprintf(err, errcap, "not authored yet"); return false; }
    char v[33], now[33];
    SDL_strlcpy(v, rv__str(&m, "version"), sizeof v);
    review_version(world_dir, now, NULL);
    if (strcmp(v, now)) { value_free(&m); SDL_snprintf(err, errcap, "your world has changes of its own: propose them, or take them back first"); return false; }
    review_dir_of(world_dir, d, sizeof d);
    char pdir[1400];
    SDL_snprintf(pdir, sizeof pdir, "%s/proposals", d);
    rv_files ps;
    rv__list(pdir, &ps);
    char pick[1800] = { 0 };
    for (int i = 0; i < ps.n && !pick[0]; i++) {   // (an accepted one from this version)
        char f[1800];
        SDL_snprintf(f, sizeof f, "%s/%s", pdir, ps.path[i]);
        review_status st;
        if (review_status_of(world_dir, f, &st) && st.accepted && st.from_here) SDL_strlcpy(pick, f, sizeof pick);
    }
    rv__free(&ps);
    if (!pick[0]) { value_free(&m); SDL_snprintf(err, errcap, "no accepted proposal from your version"); return false; }
    value p;
    if (!rv__read(pick, &p)) { value_free(&m); SDL_snprintf(err, errcap, "can't read %s", pick); return false; }
    // the result, checked before anything's written: the version's files with its changes over them -> its hash, to
    char vd[1500];
    SDL_snprintf(vd, sizeof vd, "%s/versions/%s", d, v);
    rv_files base;
    rv__list(vd, &base);
    const value *files = value_get(&p, "files");
    rv_files all = { 0 };
    for (int i = 0; i < base.n; i++) { if (all.n == all.cap) { all.cap = all.cap ? all.cap * 2 : 64; all.path = realloc(all.path, sizeof(char *) * (size_t)all.cap); } all.path[all.n++] = SDL_strdup(base.path[i]); }
    for (int k = 0; files && files->kind == V_OBJ && k < files->count; k++)
        if (rv__find(&all, files->keys[k]) < 0 && files->items[k].kind == V_STR) { if (all.n == all.cap) { all.cap = all.cap ? all.cap * 2 : 64; all.path = realloc(all.path, sizeof(char *) * (size_t)all.cap); } all.path[all.n++] = SDL_strdup(files->keys[k]); }
    if (all.n > 1) qsort(all.path, (size_t)all.n, sizeof *all.path, rv__cmp);
    crypto_sha512_ctx c;
    crypto_sha512_init(&c);
    for (int i = 0; i < all.n; i++) {
        const value *f = files && files->kind == V_OBJ ? value_get(files, all.path[i]) : NULL;
        if (f && f->kind == V_NULL) continue;   // (gone)
        size_t n = 0;
        uint8_t *data = f && f->kind == V_STR ? rv__unb64(f->s, &n) : rv__load(vd, all.path[i], &n);
        rv__hash_add(&c, all.path[i], data ? data : (const uint8_t *)"", data ? n : 0);
        if (f && f->kind == V_STR) free(data); else SDL_free(data);
    }
    char got[33];
    rv__hash_end(&c, got);
    bool ok = !strcmp(got, rv__str(&p, "to"));
    if (!ok) SDL_snprintf(err, errcap, "its changes don't make the version it says (%.8s, not %.8s)", got, rv__str(&p, "to"));
    for (int k = 0; ok && files && files->kind == V_OBJ && k < files->count; k++) {   // (then the world: its files written, the gone ones removed)
        char to[1800];
        SDL_snprintf(to, sizeof to, "%s/%s", world_dir, files->keys[k]);
        if (files->items[k].kind == V_NULL) { SDL_RemovePath(to); continue; }
        size_t n = 0;
        uint8_t *data = rv__unb64(files->items[k].s, &n);
        ok = data && rv__write(to, data, n);
        if (!ok) SDL_snprintf(err, errcap, "can't write %s", to);
        free(data);
    }
    char to_v[33];
    SDL_strlcpy(to_v, rv__str(&p, "to"), sizeof to_v);
    if (ok) ok = rv__snapshot(world_dir, to_v, err, errcap);
    if (ok) {                             // (game.review: the version accepted now, its history)
        value_set(&m, "version", value_str(to_v));
        value *h = (value *)value_get(&m, "history");
        if (h && h->kind == V_LIST) value_push(h, value_str(to_v));
        ok = rv__save(mp, &m, "a world's review (editor/engine/review.h): its authors, the version accepted, its history");
        if (!ok) SDL_snprintf(err, errcap, "can't write %s", mp);
    }
    rv__free(&base); rv__free(&all);
    value_free(&p); value_free(&m);
    return ok;
}
