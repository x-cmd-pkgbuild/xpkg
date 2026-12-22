/* host_shell.c —— **bash + zsh 的入口**（由生成的胶水 include 进来）
 *
 * 形状是 Unix 那套经典的：**读 stdin → 调能力 → 写 stdout**。
 * 带一个参数时，参数是**槽位名**（`resvg render_svg`）；不给就用主槽位。
 *
 * 宿主入口符号（**与能力无关，只与能力名有关**）：
 *   bash : <name>_struct（必需）· <name>_builtin_load（可选，4.4+）
 *   zsh  : setup_ / features_ / enables_ / boot_ / cleanup_ / finish_（裸名）
 */
#ifndef XPKG_CAP_STR
#error "这个文件只能被生成的胶水 include（胶水先定义 XPKG_CAP_*）"
#endif

/* ============ 共用的那一趟 ============ */
/* argv[0] 若是槽位名就当槽位（`resvg render_svg`），否则当主槽位的第一个参数。
 * 剩下的 argv 依次是参数（abi 2）。载荷走 stdin。 */
static int xpkg_shell_run(char **argv, int argc) {
    if (xpkg_rt_load(XPKG_CAP_STR, XPKG_CORE_BASENAME_STR) != 0) return 1;
    const char *slot = XPKG_PRIMARY_SLOT_STR;
    int first = 0;
    if (argc > 0 && argv[0] && *argv[0] && xpkg_rt_slot(argv[0])) {
        slot = argv[0];
        first = 1;
    }

    char *buf = NULL;
    size_t len = 0;
    if (xpkg_rt_read_stdin(&buf, &len) != 0) {
        fprintf(stderr, "%s: 读 stdin 失败\n", XPKG_CAP_STR);
        return 1;
    }

    /* 参数：按位置填进槽位要的那些（多了就丢，少了由 core 自己判） */
    const xpkg_slot *s = xpkg_rt_slot(slot);
    uint32_t need = s ? s->param_count : 0;
    xpkg_arg args[XPKG_MAX_ARGS];
    uint32_t argc2 = 0;
    for (int i = first; i < argc && argc2 < need && argc2 < XPKG_MAX_ARGS; i++) {
        if (!argv[i]) continue;
        args[argc2].data = argv[i];
        args[argc2].len = strlen(argv[i]);
        args[argc2].shape = XPKG_SHAPE_TEXT;
        argc2++;
    }

    char *out = NULL;
    size_t outlen = 0;
    int rc = xpkg_rt_call(slot, args, argc2, buf, len, &out, &outlen);
    free(buf);
    if (rc != 0) {
        xpkg_rt_free(out, outlen);
        fprintf(stderr, "%s: 调用 %s 失败\n", XPKG_CAP_STR, slot);
        return 1;
    }
    if (out && outlen) fwrite(out, 1, outlen, stdout);
    xpkg_rt_free(out, outlen);
    return 0;
}

/* ============ bash ============ */
#ifndef NO_BASH
typedef struct word_desc {
    char *word;
    int flags;
} WORD_DESC;
typedef struct word_list {
    struct word_list *next;
    WORD_DESC *word;
} WORD_LIST;
typedef int sh_builtin_func_t(WORD_LIST *);

struct builtin_b {
    char *name;
    sh_builtin_func_t *function;
    int flags;
    char *const *long_doc;
    const char *short_doc;
    char *handle;
};

static int XPKG_CAT(XPKG_CAP_NAME, _fn)(WORD_LIST *words) {
    /* bash 的参数是链表（word->next） */
    char *argv[XPKG_MAX_ARGS + 1];
    int argc = 0;
    /* bash 的参数链是 **word_list**（每个节点一个 word）⇒ 顺着 next 走 */
    for (WORD_LIST *w = words; w && w->word && argc < XPKG_MAX_ARGS; w = w->next) {
        argv[argc++] = w->word->word;
    }
    argv[argc] = NULL;
    return xpkg_shell_run(argv, argc);
}

/* `enable -f <so> <name>` 找的就是 <name>_struct */
XPKG_EXPORT struct builtin_b XPKG_CAT(XPKG_CAP_NAME, _struct) = {
    (char *)XPKG_CAP_STR,
    &XPKG_CAT(XPKG_CAP_NAME, _fn),
    0x01,
    0,
    (char *)XPKG_CAP_STR,
    0,
};
/* 可选的加载钩子（bash 4.4+；返回 0 = 加载失败） */
XPKG_EXPORT int XPKG_CAT(XPKG_CAP_NAME, _builtin_load)(char *name) {
    (void)name;
    return 1;
}
#endif /* NO_BASH */

/* ============ zsh ============ */
#ifndef NO_ZSH
typedef struct module *Module;
typedef struct options *Options;
typedef struct hashnode {
    void *next;
    char *nam;
    int flags;
} HashNode;
typedef int (*HandlerFunc)(char *, char **, Options, int);

struct zbuiltin {
    HashNode node;
    HandlerFunc handlerfunc;
    int minargs, maxargs, funcid;
    char *optstr, *defopts;
};
typedef struct zbuiltin ZBuiltin;

struct zfeatures {
    ZBuiltin *bn_list;
    int bn_size;
    void *cd_list;
    int cd_size;
    void *mf_list;
    int mf_size;
    void *pd_list;
    int pd_size;
    int n_abstract;
};

/* 弱符号：宿主不提供时是 NULL，不影响 dlopen 成功 */
extern char **featuresarray(Module m, struct zfeatures *f) __attribute__((weak));
extern int handlefeatures(Module m, struct zfeatures *f, int **enables) __attribute__((weak));

static int XPKG_CAT(XPKG_CAP_NAME, _zbin)(char *nam, char **args, Options ops, int func) {
    (void)nam;
    (void)ops;
    (void)func;
    /* zsh 的参数是 NULL 结尾的数组 */
    char *argv[XPKG_MAX_ARGS + 1];
    int argc = 0;
    if (args) {
        for (; args[argc] && argc < XPKG_MAX_ARGS; argc++) argv[argc] = args[argc];
    }
    argv[argc] = NULL;
    return xpkg_shell_run(argv, argc);
}

static ZBuiltin XPKG_CAT(XPKG_CAP_NAME, _bt) = {
    {NULL, (char *)XPKG_CAP_STR, 0},
    XPKG_CAT(XPKG_CAP_NAME, _zbin),
    0,
    -1,
    0,
    (char *)"",
    NULL,
};
static struct zfeatures XPKG_CAT(XPKG_CAP_NAME, _feat) = {
    &XPKG_CAT(XPKG_CAP_NAME, _bt), 1, NULL, 0, NULL, 0, NULL, 0, 0};

int setup_(Module m) {
    (void)m;
    return 0;
}
int features_(Module m, char ***features) {
    if (!featuresarray) return 1; /* 当前宿主不是 zsh */
    *features = featuresarray(m, &XPKG_CAT(XPKG_CAP_NAME, _feat));
    return 0;
}
int enables_(Module m, int **enables) {
    if (!handlefeatures) return 1;
    return handlefeatures(m, &XPKG_CAT(XPKG_CAP_NAME, _feat), enables);
}
int boot_(Module m) {
    (void)m;
    return 0;
}
int cleanup_(Module m) {
    if (!handlefeatures) return 0;
    return handlefeatures(m, &XPKG_CAT(XPKG_CAP_NAME, _feat), NULL);
}
int finish_(Module m) {
    (void)m;
    return 0;
}

/* 另一种构建用的前缀版本 */
int XPKG_CAT(XPKG_CAP_NAME, setup_)(Module m) { return setup_(m); }
int XPKG_CAT(XPKG_CAP_NAME, features_)(Module m, char ***f) { return features_(m, f); }
int XPKG_CAT(XPKG_CAP_NAME, enables_)(Module m, int **e) { return enables_(m, e); }
int XPKG_CAT(XPKG_CAP_NAME, boot_)(Module m) { return boot_(m); }
int XPKG_CAT(XPKG_CAP_NAME, cleanup_)(Module m) { return cleanup_(m); }
int XPKG_CAT(XPKG_CAP_NAME, finish_)(Module m) { return finish_(m); }
#endif /* NO_ZSH */
