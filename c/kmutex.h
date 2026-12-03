/* MiniOS 2.0 Unified Re-entrant Kernel Mutex (c/kmutex.h).
 * 100% original MIT code. MiniCC self-host compatible.
 */
#ifndef MINIOS_KMUTEX_H
#define MINIOS_KMUTEX_H

typedef struct kmutex {
    int owner;
    int depth;
    unsigned int acquires;
    unsigned int contends;
    unsigned char trace;
    unsigned char pad[3];
} kmutex_t;

#define KMUTEX_INIT { -1, 0, 0u, 0u, 0u, { 0u, 0u, 0u } }

#endif
