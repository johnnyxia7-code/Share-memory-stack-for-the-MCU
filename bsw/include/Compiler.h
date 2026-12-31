/**
 * @file    Compiler.h
 * @brief   AUTOSAR compiler abstraction (SWS_CompilerAbstraction).
 *
 * The stack itself is written in plain C99 and does not rely on memory-class
 * keywords, so the classic FUNC/P2VAR/... macros expand to ordinary C.  They
 * are provided for integrators whose generated code uses them.
 */
#ifndef COMPILER_H
#define COMPILER_H

#define AUTOMATIC
#define TYPEDEF

#ifndef NULL_PTR
#define NULL_PTR                      ((void*)0)
#endif

#if defined(__GNUC__) || defined(__clang__)
#define INLINE                        inline
#define LOCAL_INLINE                  static inline
#define COMPILER_UNUSED               __attribute__((unused))
#define COMPILER_WEAK                 __attribute__((weak))
#define COMPILER_ALIGNED(n)           __attribute__((aligned(n)))
#else
#define INLINE                        inline
#define LOCAL_INLINE                  static inline
#define COMPILER_UNUSED
#define COMPILER_WEAK
#define COMPILER_ALIGNED(n)
#endif

#define STATIC                        static

#define FUNC(rettype, memclass)                         rettype
#define FUNC_P2CONST(rettype, ptrclass, memclass)       const rettype*
#define FUNC_P2VAR(rettype, ptrclass, memclass)         rettype*
#define P2VAR(ptrtype, memclass, ptrclass)              ptrtype*
#define P2CONST(ptrtype, memclass, ptrclass)            const ptrtype*
#define CONSTP2VAR(ptrtype, memclass, ptrclass)         ptrtype* const
#define CONSTP2CONST(ptrtype, memclass, ptrclass)       const ptrtype* const
#define P2FUNC(rettype, ptrclass, fctname)              rettype (*fctname)
#define CONST(consttype, memclass)                      const consttype
#define VAR(vartype, memclass)                          vartype

/* Marks an intentionally unused parameter or variable. */
#define COMPILER_UNUSED_PARAM(x)      ((void)(x))

#endif /* COMPILER_H */
