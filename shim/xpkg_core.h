/* xpkg_core.h —— **能力侧的类型定义**（core 与 runtime 共用这一份）
 *
 * 这里定义的东西**与宿主无关**：core 填，宿主读。
 *
 * 两张表：
 *   xpkg_vtable     —— 「怎么找到能力」：描述 + 释放
 *   xpkg_descriptor —— 「能力是什么」：名字 + 一组槽位
 *
 * **槽位统一签名**（字节进、字节出），文本还是字节由 in_shape/out_shape 声明 ——
 * 宿主按声明选呈现方式（node 给 Buffer、sqlite 给 blob、python 给 bytes）。
 * 这就是「载荷形状」不再靠每个 shim 猜的地方。
 *
 * —— abi 2：槽位**带参数** ——
 *   有些能力光靠「一个载荷」不够：zhhz 的 convert 要一个「转哪种」（s2t/t2s/…）。
 *   ⇒ 槽位带一张**参数表**（名字 + 形状），调用时按位置传值。
 *
 *   **位置的约定：载荷在前，参数在后** —— `convert(文本, "s2t")`
 *   （与多数 API 一致：主数据先来，选项后随；python/sqlite/node/lua/bash 都这样）
 *
 *   参数的**名字**给 python 的关键字用法与文档用；别的宿主按位置传。
 *   v2 的参数值按**文本**解读（形状字段先留着，将来要别的形状再说）。
 */
#ifndef XPKG_CORE_H
#define XPKG_CORE_H

#include <stddef.h>
#include <stdint.h>

#define XPKG_CORE_ABI 2

/* 大小都是**写死的常量**（不是 sizeof —— 指针宽度随目标变） */
#define XPKG_VTABLE_ABI_SIZE 24u
#define XPKG_DESCRIPTOR_ABI_SIZE 32u

/* 载荷形状 */
#define XPKG_SHAPE_TEXT  0u
#define XPKG_SHAPE_BYTES 1u

/* 一个槽位最多几个参数（宿主栈上放得下就够用了） */
#define XPKG_MAX_ARGS 8

/* Windows 默认不导出符号 —— 入口必须显式 dllexport */
#if defined(_WIN32)
#  define XPKG_EXPORT __declspec(dllexport)
#else
#  define XPKG_EXPORT __attribute__((visibility("default")))
#endif

/* token 拼接：XPKG_CAT(XPKG_CAP_NAME, _struct) */
#define XPKG_CAT_(a, b) a##b
#define XPKG_CAT(a, b) XPKG_CAT_(a, b)

/** 一个参数 —— 槽位的参数表里的一条（静态数据，core 拥有） */
typedef struct xpkg_param {
    const char *name;     /* "config" */
    uint32_t shape;       /* XPKG_SHAPE_*（v2 只用 TEXT） */
} xpkg_param;

/** 调用时传的一个参数值 */
typedef struct xpkg_arg {
    const char *data;
    size_t len;
    uint32_t shape;       /* XPKG_SHAPE_* */
} xpkg_arg;

/** 一个槽位 —— 所有槽位**同一个签名**（core 侧不需要知道宿主） */
typedef struct xpkg_slot {
    const char *name;                                          /* "render_svg" */
    int (*call)(const xpkg_arg *args, uint32_t arg_count,      /* 参数（可为 NULL/0） */
                const char *in, size_t in_len,                  /* 载荷 */
                char **out, size_t *out_len);
    uint32_t in_shape;                                         /* XPKG_SHAPE_* */
    uint32_t out_shape;
    const xpkg_param *params;                                  /* 参数表（可为 NULL） */
    uint32_t param_count;
} xpkg_slot;

/** 能力的描述符 —— core 拥有（里面的字符串与槽位数组都是 core 的静态数据） */
typedef struct xpkg_descriptor {
    uint32_t abi_version;
    uint32_t struct_size;
    const char *capability;      /* "resvg" */
    const xpkg_slot *slots;      /* 静态数组 */
    uint32_t slot_count;
} xpkg_descriptor;

/** 能力侧 vtable */
typedef struct xpkg_vtable {
    uint32_t abi_version;
    uint32_t struct_size;
    int  (*describe)(xpkg_descriptor *out);
    void (*free_buf)(char *p, size_t n);
} xpkg_vtable;

#endif
