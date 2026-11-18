/**
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif

#include "libavutil/bprint.h"
#include "libavutil/cpu.h"
#include "libavutil/error.h"
#include "libavutil/macros.h"
#include "libavutil/mem.h"
#include "libavutil/pixdesc.h"
#include "libavutil/pixfmt.h"
#include "libavutil/tree.h"
#include "ops.h"
#include "ops_dispatch.h"
#include "op_list_gen_template.c"
#include "swscale.h"
#include "uops.h"
#include "uops_list.h"

static const struct {
    char full[32];
    char abbr[32];
} uop_names[SWS_UOP_TYPE_NB] = {
#define UOP_NAME(OP, ABBR) [OP] = { #OP, ABBR },
    UOPS_LIST(UOP_NAME)
};

static const struct {
    char full[16];
    char prefix[8];
} pixel_types[SWS_PIXEL_TYPE_NB] = {
    [SWS_PIXEL_NONE] = { "SWS_PIXEL_NONE", ""     },
    [SWS_PIXEL_U8]   = { "SWS_PIXEL_U8",   "U8_"  },
    [SWS_PIXEL_U16]  = { "SWS_PIXEL_U16",  "U16_" },
    [SWS_PIXEL_U32]  = { "SWS_PIXEL_U32",  "U32_" },
    [SWS_PIXEL_F32]  = { "SWS_PIXEL_F32",  "F32_" },
};

/* Print uop params either as C struct designators, or as plain values */
static void print_params(AVBPrint *bp, const SwsUOp *uop, bool designated)
{
#define FMT(FIELD, VALUE, ...)     av_bprintf(bp, designated ? ", ." FIELD " = " VALUE      : ", " VALUE, __VA_ARGS__)
#define FMT_SUB(FIELD, VALUE, ...) av_bprintf(bp, designated ? ", ." FIELD " = {" VALUE "}" : ", " VALUE, __VA_ARGS__)

    const SwsUOpParams *par = &uop->par;
    switch (uop->uop) {
    case SWS_UOP_READ_PLANAR_FH:
    case SWS_UOP_READ_PLANAR_FV:
        FMT("par.filter.type", "%s", pixel_types[par->filter.type].full);
        break;
    case SWS_UOP_RW_SHUFFLE:
        FMT("par.shuffle.clear_value", "0x%x", par->shuffle.clear_value);
        FMT("par.shuffle.read_size",   "%u",   par->shuffle.read_size);
        FMT("par.shuffle.write_size",  "%u",   par->shuffle.write_size);
        break;
    case SWS_UOP_LSHIFT:
    case SWS_UOP_RSHIFT:
        FMT("par.shift.amount", "%u", par->shift.amount);
        break;
    case SWS_UOP_PERMUTE:
    case SWS_UOP_COPY:
        FMT("par.move.num_moves", "%d", par->move.num_moves);
        FMT_SUB("par.move.dst", "%d, %d, %d, %d, %d, %d",
                par->move.dst[0], par->move.dst[1], par->move.dst[2],
                par->move.dst[3], par->move.dst[4], par->move.dst[5]);
        FMT_SUB("par.move.src", "%d, %d, %d, %d, %d, %d",
                par->move.src[0], par->move.src[1], par->move.src[2],
                par->move.src[3], par->move.src[4], par->move.src[5]);
        break;
    case SWS_UOP_PACK:
    case SWS_UOP_UNPACK:
        FMT_SUB("par.pack.pattern", "%d, %d, %d, %d",
                par->pack.pattern[0], par->pack.pattern[1],
                par->pack.pattern[2], par->pack.pattern[3]);
        break;
    case SWS_UOP_ADD:
    case SWS_UOP_MIN:
    case SWS_UOP_MAX:
        FMT_SUB("par.vec4.indices", "%d, %d, %d, %d",
                par->vec4.indices[0], par->vec4.indices[1],
                par->vec4.indices[2], par->vec4.indices[3]);
        break;
    case SWS_UOP_CLEAR:
        FMT("par.clear.one",  "0x%x", par->clear.one);
        FMT("par.clear.zero", "0x%x", par->clear.zero);
        break;
    case SWS_UOP_LINEAR:
        FMT("par.lin.one",  "0x%05x", par->lin.one);
        FMT("par.lin.zero", "0x%05x", par->lin.zero);
        break;
    case SWS_UOP_DITHER:
        FMT_SUB("par.dither.y_offset", "%u, %u, %u, %u",
                par->dither.y_offset[0], par->dither.y_offset[1],
                par->dither.y_offset[2], par->dither.y_offset[3]);
        FMT("par.dither.size_log2", "%u", par->dither.size_log2);
        break;
    case SWS_UOP_LUT_3D:
        FMT("par.lut3d.dynamic", "%d", par->lut3d.dynamic);
        break;
    }

#undef FMT
#undef FMT_SUB
}

static int generate_entry_struct(void *opaque, void *key)
{
    const SwsUOp *ref = opaque;
    const SwsUOp *uop = key;
    AVBPrint *bp = ref->data.opaque;
    char name[SWS_UOP_NAME_MAX];
    ff_sws_uop_name(uop, name);
    av_bprintf(bp, " \\\n    MACRO(__VA_ARGS__, %-40s", name);
    av_bprintf(bp, ", .type = %-13s, .uop = %-24s, .mask = 0x%x",
               pixel_types[uop->type].full, uop_names[uop->uop].full, uop->mask);
    print_params(bp, uop, true);
    av_bprintf(bp, ")");
    return 0;
}

static int generate_entry_args(void *opaque, void *key)
{
    const SwsUOp *ref = opaque;
    const SwsUOp *uop = key;
    AVBPrint *bp = ref->data.opaque;
    char name[SWS_UOP_NAME_MAX];
    ff_sws_uop_name(uop, name);
    av_bprintf(bp, " \\\n    MACRO(__VA_ARGS__, %-40s, %-13s, %-24s, 0x%x",
               name, pixel_types[uop->type].full, uop_names[uop->uop].full, uop->mask);
    print_params(bp, uop, false);
    av_bprintf(bp, ")");
    return 0;
}

static int generate_entry_nasm(void *opaque, void *key)
{
    const SwsUOp *ref = opaque;
    const SwsUOp *uop = key;
    AVBPrint *bp = ref->data.opaque;
    char name[SWS_UOP_NAME_MAX];
    ff_sws_uop_name(uop, name);
    av_bprintf(bp, "\n    DECL_OP %%1, %-40s, %-13s, %-24s, 0x%x",
               name, pixel_types[uop->type].full, uop_names[uop->uop].full, uop->mask);
    print_params(bp, uop, false);
    return 0;
}

/* One per slice thread */
struct EnumPriv {
    const struct Backend *backend;
    struct AVTreeNode *root;
    SwsContext *ctx;
    SwsGraph *graph;
    int ret;
};

static int register_uop(struct EnumPriv *s, SwsUOp *uop)
{
    if (av_tree_find(s->root, uop, ff_sws_uop_cmp_v, NULL))
        return 0;

    SwsUOp *key = av_memdup(uop, sizeof(*uop));
    if (!key)
        return AVERROR(ENOMEM);
    memset(&key->data, 0, sizeof(key->data));

    struct AVTreeNode *node = av_tree_node_alloc();
    if (!node) {
        av_free(key);
        return AVERROR(ENOMEM);
    }

    av_tree_insert(&s->root, key, ff_sws_uop_cmp_v, &node);
    if (node) {
        av_free(node);
        av_free(key);
    }
    return 0;
}

static int register_flags(SwsContext *ctx, const SwsOpList *ops, SwsUOpFlags flags)
{
    SwsUOpList *uops = ff_sws_uop_list_alloc();
    if (!uops)
        return AVERROR(ENOMEM);

    int ret = ff_sws_ops_translate(ctx, ops, flags | SWS_UOP_FLAG_NO_DATA, uops);
    if (ret < 0)
        goto fail;

    for (int i = 0; i < uops->num_ops; i++) {
        SwsUOp *uop = &uops->ops[i];
        if (flags & SWS_UOP_FLAG_PUN_BYTE) {
            if (ff_sws_uop_is_type_invariant(uop->uop))
                uop->type = SWS_PIXEL_U8;
        }

        ret = register_uop(ctx->opaque, uop);
        if (ret < 0)
            goto fail;
    }

fail:
    ff_sws_uop_list_free(&uops);
    return ret;
}

enum {
    COMMON_FLAGS = SWS_UOP_FLAG_EXPAND_BIT | SWS_UOP_FLAG_READ_PALETTE |
                   SWS_UOP_FLAG_VEC4 | SWS_UOP_FLAG_PUN_FLOAT,
};

typedef struct Backend {
    const char *name;
    const char *guard; /* include guard for the generated C header */
    SwsUOpFlags flags; /* flags used by the backend */
} Backend;

static const Backend backends[] = {
    {
        .name  = "c",
        .guard = "SWSCALE_UOPS_MACROS_H",
        .flags = COMMON_FLAGS,
    }, {
        .name  = "x86",
        .guard = "SWSCALE_X86_UOPS_MACROS_H",
        .flags = COMMON_FLAGS | SWS_UOP_FLAG_PSHUFB | SWS_UOP_FLAG_PUN_BYTE,
    },
};

static const Backend *find_backend(const char *name)
{
    for (int i = 0; i < FF_ARRAY_ELEMS(backends); i++) {
        if (!strcmp(backends[i].name, name))
            return &backends[i];
    }
    return NULL;
}

static int register_uops(SwsContext *ctx, const SwsOpList *ops,
                         SwsCompiledOp *out)
{
    const struct EnumPriv *s = ctx->opaque;
    int ret = register_flags(ctx, ops, s->backend->flags);
    if (ret < 0)
        return ret;

    *out = (SwsCompiledOp) {0}; /* dummy value, will be immediately freed */
    return 0;
}

/* Dummy backend that just registers all seen uops */
static const SwsOpBackend backend_uops = {
    .name    = "uops_gen",
    .compile = register_uops,
};

static int register_all_uops(SwsContext *ctx, void *opaque, int threadnr,
                             SwsOpList *ops)
{
    const struct EnumPriv *threads = opaque;
    const struct EnumPriv *s = &threads[threadnr];

    /* ff_sws_compile_pass() takes over ownership of `ops` */
    SwsOpList *copy = ff_sws_op_list_duplicate(ops);
    if (!copy)
        return AVERROR(ENOMEM);

    const int flags = SWS_OP_FLAG_DRY_RUN | SWS_OP_FLAG_SPLIT_MEMCPY;
    return ff_sws_compile_pass(s->graph, &backend_uops, &copy, flags, NULL, NULL);
}

/* Limit the range of av_tree_enumerate() to only matching uop and type */
static int enum_type(void *opaque, void *elem)
{
    const SwsUOp *a = opaque, *b = elem;
    if (a->type != b->type)
        return (int) b->type - a->type;
    if (a->uop != b->uop)
        return (int) b->uop - a->uop;
    return 0;
}

static int free_uop_key(void *opaque, void *key)
{
    av_free(key);
    return 0;
}

static void free_uops(struct AVTreeNode **root)
{
    av_tree_enumerate(*root, NULL, NULL, free_uop_key);
    av_tree_destroy(*root);
    *root = NULL;
}

static int merge_uop(void *opaque, void *key)
{
    struct EnumPriv *s = opaque;
    int ret = register_uop(s, key);
    if (ret < 0)
        s->ret = ret;
    return 0;
}

/* Returns representative 4:4:4 planar pixel formats */
static bool is_representative(enum AVPixelFormat fmt, const AVPixFmtDescriptor *desc)
{
    if (!desc->nb_components || (desc->flags & AV_PIX_FMT_FLAG_PAL))
        return false; /* pseudo-formats */
    if (av_pix_fmt_count_planes(fmt) != desc->nb_components)
        return false; /* packed formats */

    const int depth  = desc->comp[0].depth;
    const bool be    = desc->flags & AV_PIX_FMT_FLAG_BE;
    const bool alpha = desc->flags & AV_PIX_FMT_FLAG_ALPHA;
    if (be && alpha)
        return false; /* redundant, already enumerated individually */
    if (desc->log2_chroma_w || desc->log2_chroma_h)
        return false; /* doesn't affect the color encoding */
    if (desc->flags & AV_PIX_FMT_FLAG_FLOAT)
        return depth == 32; /* all float formats are equivalent; pick one */
    if (depth % 8 == 0)
        return true; /* standard, full range formats */

    /* Include exactly one reduced bit depth format */
    return depth == 10 && !be && !alpha && !desc->comp[0].shift;
}

/* Enumerate a representative subset of all possible conversion paths */
static int enum_subset(SwsContext *ctx, struct EnumPriv *threads)
{
#define REGISTER(SRC, DST, FLAGS)                                               \
    do {                                                                        \
        int ret = ff_sws_enum_op_lists(ctx, threads, SRC, DST, FLAGS,           \
                                       register_all_uops);                      \
        if (ret < 0)                                                            \
            return ret;                                                         \
    } while (0)

    /* Representative subset of formats: covers one planar pixel format of
     * each value range, bit depth, and color system */
    enum AVPixelFormat subset[AV_PIX_FMT_NB + 1];
    const AVPixFmtDescriptor *desc = NULL;
    int nb_sub = 0;

    while ((desc = av_pix_fmt_desc_next(desc))) {
        enum AVPixelFormat fmt = av_pix_fmt_desc_get_id(desc);
        if (is_representative(fmt, desc))
            subset[nb_sub++] = fmt;
    }
    subset[nb_sub] = AV_PIX_FMT_NONE;

    /**
     * All direct unscaled format conversions. We (separately) enumerate the
     * possible color ranges/spaces, as some of these collapse into shifts.
     */
    REGISTER(  NULL,   NULL, ENUM_COLOR_RANGE | ENUM_ROUNDING);
    REGISTER(  NULL,   NULL, ENUM_COLOR_SPACE);

    /**
     * All scaling + matrix configurations. The exact choice of scaler doesn't
     * affect the generated uops, so long as we hit all special/fast paths.
     */
    REGISTER(  NULL,   NULL, ENUM_SCALE_VERT | ENUM_COLOR_SPACE);
    REGISTER(  NULL, subset, ENUM_SCALE_HORZ | ENUM_SCALER);

    /**
     * All colorspace conversion chains; limited to the representative formats
     * only. This results in the same op list since color processing only
     * depends on the bit depth; not the exact layout.
     */
    REGISTER(subset, subset, ENUM_COLOR_ALL);
    REGISTER(subset, subset, ENUM_LUT3D);

    return 0;
#undef REGISTER
}

/* Exhaustively enumerate all possible conversion paths */
static int enum_exhaustive(SwsContext *ctx, struct EnumPriv *threads)
{
    SwsEnumFlags flags = ENUM_SCALE_ALL | ENUM_COLOR_ALL | ENUM_ROUNDING |
                         ENUM_DITHER    | ENUM_LUT3D;

    int ret = ff_sws_enum_op_lists(ctx, threads, NULL, NULL, flags, register_all_uops);
    if (ret < 0)
        return ret;

    /* Exception: Scaler variants only affect the scaling ops themselves */
    return ff_sws_enum_op_lists(ctx, threads, NULL, NULL,
                                ENUM_SCALE_ALL | ENUM_SCALER,
                                register_all_uops);
}

/**
 * Collect all unique SwsUOps used by `backend` into a newly allocated tree.
 *
 * This function can be quite slow as it iterates over many combinations of
 * pixel formats and options.
 *
 * Returns 0 or a negative error code. On success, the tree is returned via
 * `root`, and must be freed with free_uops() by the caller.
 */
static int collect_uops(struct AVTreeNode **root, const Backend *backend,
                        bool exhaustive)
{
    int ret;

    /* Use slice threading to speed up tree building */
    int nb_threads = av_cpu_count();
    nb_threads = FFMAX(nb_threads, 1);
    struct EnumPriv *threads = av_calloc(nb_threads, sizeof(*threads));
    if (!threads) {
        ret = AVERROR(ENOMEM);
        goto fail;
    }

    for (int i = 0; i < nb_threads; i++) {
        struct EnumPriv *s = &threads[i];
        s->backend = backend;

        /* Allocate dummy graph and context for ff_sws_compile_pass() */
        s->graph = ff_sws_graph_alloc();
        s->ctx = sws_alloc_context();
        if (!s->graph || !s->ctx) {
            ret = AVERROR(ENOMEM);
            goto fail;
        }

        /* Use this to plumb the enum state through all the layers of abstraction */
        s->graph->ctx  = s->ctx;
        s->ctx->opaque = s;
    }

    struct EnumPriv *s = &threads[0];
    SwsContext *ctx = s->ctx;

    /* Parameters that affect ff_sws_enum_op_lists() / ff_sws_op_list_generate() */
    ctx->scaler  = SWS_SCALE_BILINEAR; /* cheaper to generate filter kernels */
    ctx->threads = nb_threads;

    ret = exhaustive ? enum_exhaustive(ctx, threads)
                     : enum_subset(ctx, threads);
    if (ret < 0)
        goto fail;

    /* Merge the resulting uop trees into the first thread's */
    for (int i = 1; i < nb_threads; i++)
        av_tree_enumerate(threads[i].root, s, NULL, merge_uop);
    if ((ret = s->ret) < 0)
        goto fail;

    *root = s->root;
    s->root = NULL;

fail:
    for (int i = 0; threads && i < nb_threads; i++) {
        free_uops(&threads[i].root);
        ff_sws_graph_free(&threads[i].graph);
        sws_free_context(&threads[i].ctx);
    }
    av_free(threads);
    return ret;
}

#define BPRINT_STR(str) av_bprint_append_data(bp, str, strlen(str))

/**
 * Generate a set of boilerplate C preprocessor macros for describing and
 * programmatically iterating over all SwsUOps in the tree at `root`.
 *
 * Returns 0 or a negative error code. On success, an allocated string is
 * returned via `out_str`, and must be av_free()'d by the caller.
 */
static int print_macros(struct AVTreeNode *root, const Backend *backend,
                        char **out_str)
{
    AVBPrint bprint, *const bp = &bprint;
    av_bprint_init(bp, 0, AV_BPRINT_SIZE_UNLIMITED);

    BPRINT_STR(
"/**\n"
" * This file is automatically generated. Do not edit manually.\n"
" * To regenerate, run: make fate-sws-uops-macros GEN=1\n"
" *\n"
" * It is safe to clear the contents of this file to work around\n"
" * bootstrapping issues when regenerating.\n"
" */\n"
"\n");
    av_bprintf(bp, "#ifndef %s\n#define %s\n\n", backend->guard, backend->guard);
    BPRINT_STR(
"/**\n"
" * Boilerplate helper macros, for template-based backends. These will be\n"
" * instantiated like this, with parameters in struct order:\n"
" *   MACRO(__VA_ARGS__, NAME, TYPE, UOP, MASK, [PARAMS,])\n"
" * The _STRUCT variants pass all arguments in C struct syntax, while the\n"
" * plain variants give them as separate C values (e.g. for use in calls)\n"
" */\n"
"#define SWS_GLUE3(x, y, z) x ## _ ## y ## _ ## z\n"
"#define SWS_FOR(TYPE, UOP, MACRO, ...) \\\n"
"    SWS_GLUE3(SWS_FOR, TYPE, UOP)(MACRO, __VA_ARGS__)\n"
"#define SWS_FOR_STRUCT(TYPE, UOP, MACRO, ...) \\\n"
"    SWS_GLUE3(SWS_FOR_STRUCT, TYPE, UOP)(MACRO, __VA_ARGS__)\n"
"\n");

    SwsUOp key = { .data.opaque = bp };
    for (key.type = SWS_PIXEL_NONE + 1; key.type < SWS_PIXEL_TYPE_NB; key.type++) {
        for (key.uop = SWS_UOP_INVALID + 1; key.uop < SWS_UOP_TYPE_NB; key.uop++) {
            const char *macro  = uop_names[key.uop].full + sizeof("SWS_UOP_") - 1;
            const char *prefix = pixel_types[key.type].prefix;
            av_bprintf(bp, "#define SWS_FOR_%s%s(MACRO, ...)", prefix, macro);
            av_tree_enumerate(root, &key, enum_type, generate_entry_args);
            av_bprintf(bp, "\n");
            av_bprintf(bp, "#define SWS_FOR_STRUCT_%s%s(MACRO, ...)", prefix, macro);
            av_tree_enumerate(root, &key, enum_type, generate_entry_struct);
            av_bprintf(bp, "\n");
        }
    }

    av_bprintf(bp, "\n#endif /* %s */", backend->guard);
    return av_bprint_finalize(bp, out_str);
}

/**
 * Generate the equivalent NASM macros, as one DECL_<TYPE>_<UOP> macro per
 * uop group. Same return semantics as print_macros().
 */
static int print_nasm_macros(struct AVTreeNode *root, char **out_str)
{
    AVBPrint bprint, *const bp = &bprint;
    av_bprint_init(bp, 0, AV_BPRINT_SIZE_UNLIMITED);

    BPRINT_STR(
";******************************************************************************\n"
";* This file is automatically generated. Do not edit manually.\n"
";* To regenerate, run: make fate-sws-uops-macros GEN=1\n"
";*\n"
";* It is safe to clear the contents of this file to work around\n"
";* bootstrapping issues when regenerating.\n"
";*\n"
";* Boilerplate helper macros, for template-based backends. Invoking\n"
";* DECL_<TYPE>_<UOP> MACRO will instantiate, for every matching uop:\n"
";*   DECL_OP MACRO, NAME, TYPE, UOP, MASK, [PARAMS]\n"
";* with parameters in struct order.\n"
";******************************************************************************\n"
"\n"
"%define SWS_UOPS_MACROS 1");

    SwsUOp key = { .data.opaque = bp };
    for (key.type = SWS_PIXEL_NONE + 1; key.type < SWS_PIXEL_TYPE_NB; key.type++) {
        for (key.uop = SWS_UOP_INVALID + 1; key.uop < SWS_UOP_TYPE_NB; key.uop++) {
            const char *macro  = uop_names[key.uop].full + sizeof("SWS_UOP_") - 1;
            const char *prefix = pixel_types[key.type].prefix;
            av_bprintf(bp, "\n\n%%macro DECL_%s%s 1", prefix, macro);
            av_tree_enumerate(root, &key, enum_type, generate_entry_nasm);
            av_bprintf(bp, "\n%%endmacro");
        }
    }

    return av_bprint_finalize(bp, out_str);
}

static int write_file(const char *path, const char *str)
{
    FILE *out = fopen(path, "wb");
    if (!out) {
        int ret = AVERROR(errno);
        fprintf(stderr, "Failed to open %s: %s\n", path, av_err2str(ret));
        return ret;
    }

    int ret = 0;
    if (fputs(str, out) < 0 || fputc('\n', out) < 0)
        ret = AVERROR(EIO);
    if (fclose(out) != 0 && ret >= 0)
        ret = AVERROR(errno);
    return ret;
}

static int usage(void)
{
    fprintf(stderr, "Usage: uops_macros_gen [-backend BACKEND] [-nasm FILE] [-exhaustive]\n"
                    "Writes C macros to stdout, and optionally NASM macros to FILE\n"
                    "BACKEND is one of: c (default), x86\n"
                    "-exhaustive enumerates every combination of options (slow)\n");
    return 1;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    const Backend *backend = &backends[0];
    const char *nasm_path = NULL;
    bool exhaustive = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-exhaustive")) {
            exhaustive = true;
        } else if (i + 1 >= argc) {
            return usage();
        } else if (!strcmp(argv[i], "-backend")) {
            backend = find_backend(argv[++i]);
            if (!backend)
                return usage();
        } else if (!strcmp(argv[i], "-nasm")) {
            nasm_path = argv[++i];
        } else {
            return usage();
        }
    }

    struct AVTreeNode *root = NULL;
    int ret = collect_uops(&root, backend, exhaustive);
    if (ret < 0)
        return ret;

    char *macros = NULL;
    ret = print_macros(root, backend, &macros);
    if (ret >= 0)
        puts(macros);
    av_free(macros);

    if (ret >= 0 && nasm_path) {
        ret = print_nasm_macros(root, &macros);
        if (ret >= 0)
            ret = write_file(nasm_path, macros);
        av_free(macros);
    }

    free_uops(&root);
    return ret;
}
