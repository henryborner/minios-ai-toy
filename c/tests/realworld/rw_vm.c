/* MiniCC M14c - stack bytecode VM with call frames.
 *
 * 100% original MIT code.  Executes recursive Fibonacci, bubble sort, a
 * recursive merge sort and several arithmetic loops.  Programs are emitted
 * into a small instruction array at startup; output is deterministic.
 */
#include "rw_common.h"

enum {
    OP_HALT = 0, OP_PUSH, OP_PUSHR, OP_DUP, OP_DROP,
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_NEG,
    OP_LT, OP_LE, OP_GT, OP_GE, OP_EQ, OP_NE,
    OP_JMP, OP_JZ, OP_JNZ,
    OP_LOAD, OP_STORE, OP_LOADG, OP_STOREG,
    OP_LOADGI, OP_STOREGI,
    OP_CALL, OP_RETVAL, OP_RET,
    OP_PRINT, OP_MARK
};

#define VM_STEPS 20000000

static int g_code[32768];
static int g_ncode;
static int g_lab[128];
static int g_nlab;

static int newlab(void)
{
    return g_nlab++;
}

static void place(int l)
{
    g_lab[l] = g_ncode;
}

static int emit(int op, int arg)
{
    int at = g_ncode;
    g_code[g_ncode++] = op;
    g_code[g_ncode++] = arg;
    return at;
}

/* Forward labels are not known when the branch is emitted, so record every
 * patch request and resolve it after the whole program has been laid out. */
static int g_pat_at[512];
static int g_pat_lab[512];
static int g_npat;

static void patch(int at, int l)
{
    g_pat_at[g_npat] = at;
    g_pat_lab[g_npat] = l;
    g_npat++;
}

static void jump(int op, int l)
{
    int at = emit(op, 0);
    patch(at, l);
}

static void resolve_patches(void)
{
    int i;
    for (i = 0; i < g_npat; i++)
        g_code[g_pat_at[i] + 1] = g_lab[g_pat_lab[i]];
}

/* Runtime state. */
static int st[2048];
static int sp;
static int fp;
static int cst[512];
static int csp;
static int gmem[256];
static int retval;
static int out_count;

static void vm_push(int v)
{
    if (sp < (int)(sizeof(st) / sizeof(st[0])))
        st[sp++] = v;
}

static int vm_pop(void)
{
    if (sp <= 0)
        return 0;
    return st[--sp];
}

static int vm_top(void)
{
    return sp > 0 ? st[sp - 1] : 0;
}

static void vm_run(void)
{
    int pc = 0;
    int steps = 0;

    sp = 0;
    fp = 0;
    csp = 0;
    retval = 0;
    while (pc >= 0 && pc + 1 < g_ncode && steps++ < VM_STEPS) {
        int op = g_code[pc];
        int arg = g_code[pc + 1];
        pc += 2;
        switch (op) {
        case OP_HALT:
            return;
        case OP_PUSH: vm_push(arg); break;
        case OP_PUSHR: vm_push(retval); break;
        case OP_DUP: vm_push(vm_top()); break;
        case OP_DROP: (void)vm_pop(); break;
        case OP_ADD: { int b = vm_pop(); int a = vm_pop(); vm_push(a + b); break; }
        case OP_SUB: { int b = vm_pop(); int a = vm_pop(); vm_push(a - b); break; }
        case OP_MUL: { int b = vm_pop(); int a = vm_pop(); vm_push(a * b); break; }
        case OP_DIV: { int b = vm_pop(); int a = vm_pop(); vm_push(b == 0 ? 0 : a / b); break; }
        case OP_MOD: { int b = vm_pop(); int a = vm_pop(); vm_push(b == 0 ? 0 : a % b); break; }
        case OP_NEG: vm_push(-vm_pop()); break;
        case OP_LT: { int b = vm_pop(); int a = vm_pop(); vm_push(a < b); break; }
        case OP_LE: { int b = vm_pop(); int a = vm_pop(); vm_push(a <= b); break; }
        case OP_GT: { int b = vm_pop(); int a = vm_pop(); vm_push(a > b); break; }
        case OP_GE: { int b = vm_pop(); int a = vm_pop(); vm_push(a >= b); break; }
        case OP_EQ: { int b = vm_pop(); int a = vm_pop(); vm_push(a == b); break; }
        case OP_NE: { int b = vm_pop(); int a = vm_pop(); vm_push(a != b); break; }
        case OP_JMP: pc = arg; break;
        case OP_JZ: if (vm_pop() == 0) pc = arg; break;
        case OP_JNZ: if (vm_pop() != 0) pc = arg; break;
        case OP_LOAD: vm_push(st[fp + arg]); break;
        case OP_STORE: st[fp + arg] = vm_pop(); break;
        case OP_LOADG: vm_push(gmem[arg & 255]); break;
        case OP_STOREG: gmem[arg & 255] = vm_pop(); break;
        case OP_LOADGI: {
            int idx = vm_pop();
            vm_push(gmem[idx & 255]);
            break;
        }
        case OP_STOREGI: {
            int val = vm_pop();
            int idx = vm_pop();
            gmem[idx & 255] = val;
            break;
        }
        case OP_CALL: {
            int nargs = vm_pop();
            cst[csp++] = pc;
            cst[csp++] = fp;
            fp = sp - nargs;
            pc = arg;
            break;
        }
        case OP_RETVAL:
            retval = vm_pop();
            break;
        case OP_RET:
            if (csp >= 2) {
                sp = fp;
                fp = cst[--csp];
                pc = cst[--csp];
            } else {
                pc = g_ncode;
            }
            break;
        case OP_PRINT:
            rw_out("VM|P|%d\n", vm_pop());
            out_count++;
            break;
        case OP_MARK:
            rw_out("VM|M|%d\n", arg);
            break;
        default:
            return;
        }
    }
    rw_out("VM|ABORT|steps=%d|pc=%d\n", steps, pc);
}

/* ------------------------------------------------------------------ */
/* Program generation                                                  */
/* ------------------------------------------------------------------ */
static void emit_zeros(int n)
{
    int i;
    for (i = 0; i < n; i++)
        emit(OP_PUSH, 0);
}

static void build_program(void)
{
    int l_fib, l_fib_rec;
    int l_bub, l_bub_outer, l_bub_inner, l_bub_nexti, l_bub_done;
    int l_bub_skip;
    int l_ms, l_ms_done, l_ms_l1, l_ms_left, l_ms_right, l_ms_back;
    int l_ms_take_right, l_ms_mb;
    int l_sq, l_sq_loop, l_sq_done;
    int l_gcd, l_gcd_loop, l_gcd_done;
    int l_col, l_col_next, l_col_inner, l_col_finish, l_col_even;
    int l_col_nobest, l_col_done;
    int t;
    int i;
    static const int vals[12] = {
        37, -5, 88, 0, 12, -99, 45, 3, 27, 64, -1, 8
    };

    g_ncode = 0;
    g_nlab = 0;
    g_npat = 0;
    l_fib = newlab();
    l_fib_rec = newlab();
    l_bub = newlab();
    l_bub_outer = newlab();
    l_bub_inner = newlab();
    l_bub_nexti = newlab();
    l_bub_done = newlab();
    l_bub_skip = newlab();
    l_ms = newlab();
    l_ms_done = newlab();
    l_ms_l1 = newlab();
    l_ms_left = newlab();
    l_ms_right = newlab();
    l_ms_back = newlab();
    l_ms_take_right = newlab();
    l_ms_mb = newlab();
    l_sq = newlab();
    l_sq_loop = newlab();
    l_sq_done = newlab();
    l_gcd = newlab();
    l_gcd_loop = newlab();
    l_gcd_done = newlab();
    l_col = newlab();
    l_col_next = newlab();
    l_col_inner = newlab();
    l_col_finish = newlab();
    l_col_even = newlab();
    l_col_nobest = newlab();
    l_col_done = newlab();

    /* ---------------- main ---------------- */
    emit(OP_MARK, 1);
    emit(OP_PUSH, 20);
    emit(OP_PUSH, 1);
    jump(OP_CALL, l_fib);
    emit(OP_PUSHR, 0);
    emit(OP_PRINT, 0);

    emit(OP_MARK, 2);
    for (i = 0; i < 12; i++) {
        emit(OP_PUSH, vals[i]);
        emit(OP_STOREG, i);
    }
    emit(OP_PUSH, 0);
    emit(OP_PUSH, 12);
    emit(OP_PUSH, 2);
    jump(OP_CALL, l_bub);
    for (i = 0; i < 12; i++) {
        emit(OP_LOADG, i);
        emit(OP_PRINT, 0);
    }

    emit(OP_MARK, 3);
    for (i = 0; i < 12; i++) {
        emit(OP_PUSH, vals[i]);
        emit(OP_STOREG, i);
    }
    emit(OP_PUSH, 0);
    emit(OP_PUSH, 12);
    emit(OP_PUSH, 2);
    jump(OP_CALL, l_ms);
    for (i = 0; i < 12; i++) {
        emit(OP_LOADG, i);
        emit(OP_PRINT, 0);
    }

    emit(OP_MARK, 4);
    emit(OP_PUSH, 0);
    jump(OP_CALL, l_sq);
    emit(OP_PUSHR, 0);
    emit(OP_PRINT, 0);

    emit(OP_MARK, 5);
    emit(OP_PUSH, 1071);
    emit(OP_PUSH, 462);
    emit(OP_PUSH, 2);
    jump(OP_CALL, l_gcd);
    emit(OP_PUSHR, 0);
    emit(OP_PRINT, 0);

    emit(OP_MARK, 6);
    emit(OP_PUSH, 0);
    jump(OP_CALL, l_col);
    emit(OP_PUSHR, 0);
    emit(OP_PRINT, 0);
    emit(OP_MARK, 7);
    emit(OP_LOADG, 200);
    emit(OP_PRINT, 0);
    emit(OP_HALT, 0);

    /* ---------------- fib(n) ---------------- */
    place(l_fib);
    emit(OP_LOAD, 0);
    emit(OP_PUSH, 2);
    emit(OP_LT, 0);
    t = emit(OP_JZ, 0);
    emit(OP_LOAD, 0);
    emit(OP_RETVAL, 0);
    emit(OP_RET, 0);
    place(l_fib_rec);
    patch(t, l_fib_rec);
    emit(OP_LOAD, 0);
    emit(OP_PUSH, 1);
    emit(OP_SUB, 0);
    emit(OP_PUSH, 1);
    jump(OP_CALL, l_fib);
    emit(OP_PUSHR, 0);
    emit(OP_LOAD, 0);
    emit(OP_PUSH, 2);
    emit(OP_SUB, 0);
    emit(OP_PUSH, 1);
    jump(OP_CALL, l_fib);
    emit(OP_PUSHR, 0);
    emit(OP_ADD, 0);
    emit(OP_RETVAL, 0);
    emit(OP_RET, 0);

    /* ---------------- bubble(lo,hi); locals i,j,tmp ---------------- */
    place(l_bub);
    emit_zeros(3);
    emit(OP_LOAD, 0);
    emit(OP_STORE, 2);
    place(l_bub_outer);
    emit(OP_LOAD, 2);
    emit(OP_LOAD, 1);
    emit(OP_PUSH, 1);
    emit(OP_SUB, 0);
    emit(OP_GE, 0);
    t = emit(OP_JNZ, 0);
    patch(t, l_bub_done);
    emit(OP_LOAD, 0);
    emit(OP_STORE, 3);
    place(l_bub_inner);
    emit(OP_LOAD, 3);
    emit(OP_LOAD, 1);
    emit(OP_PUSH, 1);
    emit(OP_SUB, 0);
    emit(OP_LOAD, 2);
    emit(OP_SUB, 0);
    emit(OP_GE, 0);
    t = emit(OP_JNZ, 0);
    patch(t, l_bub_nexti);
    emit(OP_LOAD, 3);
    emit(OP_LOADGI, 0);
    emit(OP_LOAD, 3);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_LOADGI, 0);
    emit(OP_LE, 0);
    t = emit(OP_JNZ, 0);
    patch(t, l_bub_skip);
    emit(OP_LOAD, 3);
    emit(OP_LOADGI, 0);
    emit(OP_STORE, 4);
    emit(OP_LOAD, 3);
    emit(OP_LOAD, 3);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_LOADGI, 0);
    emit(OP_STOREGI, 0);
    emit(OP_LOAD, 3);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_LOAD, 4);
    emit(OP_STOREGI, 0);
    place(l_bub_skip);
    emit(OP_LOAD, 3);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 3);
    jump(OP_JMP, l_bub_inner);
    place(l_bub_nexti);
    emit(OP_LOAD, 2);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 2);
    jump(OP_JMP, l_bub_outer);
    place(l_bub_done);
    emit(OP_RET, 0);

    /* ---------------- merge_sort(lo,hi); locals mid,i,j,k,t ------------- */
    place(l_ms);
    emit_zeros(5);
    emit(OP_LOAD, 1);
    emit(OP_LOAD, 0);
    emit(OP_SUB, 0);
    emit(OP_PUSH, 2);
    emit(OP_LT, 0);
    t = emit(OP_JNZ, 0);
    patch(t, l_ms_done);
    emit(OP_LOAD, 0);
    emit(OP_LOAD, 1);
    emit(OP_ADD, 0);
    emit(OP_PUSH, 2);
    emit(OP_DIV, 0);
    emit(OP_STORE, 2);
    emit(OP_LOAD, 0);
    emit(OP_LOAD, 2);
    emit(OP_PUSH, 2);
    jump(OP_CALL, l_ms);
    emit(OP_LOAD, 2);
    emit(OP_LOAD, 1);
    emit(OP_PUSH, 2);
    jump(OP_CALL, l_ms);
    emit(OP_LOAD, 0);
    emit(OP_STORE, 3);
    emit(OP_LOAD, 2);
    emit(OP_STORE, 4);
    emit(OP_PUSH, 0);
    emit(OP_STORE, 5);
    place(l_ms_l1);
    emit(OP_LOAD, 3);
    emit(OP_LOAD, 2);
    emit(OP_LT, 0);
    t = emit(OP_JZ, 0);
    patch(t, l_ms_right);
    emit(OP_LOAD, 4);
    emit(OP_LOAD, 1);
    emit(OP_LT, 0);
    t = emit(OP_JZ, 0);
    patch(t, l_ms_left);
    emit(OP_LOAD, 3);
    emit(OP_LOADGI, 0);
    emit(OP_LOAD, 4);
    emit(OP_LOADGI, 0);
    emit(OP_LE, 0);
    t = emit(OP_JZ, 0);
    patch(t, l_ms_take_right);
    emit(OP_LOAD, 5);
    emit(OP_PUSH, 128);
    emit(OP_ADD, 0);
    emit(OP_LOAD, 3);
    emit(OP_LOADGI, 0);
    emit(OP_STOREGI, 0);
    emit(OP_LOAD, 5);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 5);
    emit(OP_LOAD, 3);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 3);
    jump(OP_JMP, l_ms_l1);
    place(l_ms_take_right);
    emit(OP_LOAD, 5);
    emit(OP_PUSH, 128);
    emit(OP_ADD, 0);
    emit(OP_LOAD, 4);
    emit(OP_LOADGI, 0);
    emit(OP_STOREGI, 0);
    emit(OP_LOAD, 5);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 5);
    emit(OP_LOAD, 4);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 4);
    jump(OP_JMP, l_ms_l1);
    place(l_ms_left);
    emit(OP_LOAD, 3);
    emit(OP_LOAD, 2);
    emit(OP_LT, 0);
    t = emit(OP_JZ, 0);
    patch(t, l_ms_back);
    emit(OP_LOAD, 5);
    emit(OP_PUSH, 128);
    emit(OP_ADD, 0);
    emit(OP_LOAD, 3);
    emit(OP_LOADGI, 0);
    emit(OP_STOREGI, 0);
    emit(OP_LOAD, 5);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 5);
    emit(OP_LOAD, 3);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 3);
    jump(OP_JMP, l_ms_left);
    place(l_ms_right);
    emit(OP_LOAD, 4);
    emit(OP_LOAD, 1);
    emit(OP_LT, 0);
    t = emit(OP_JZ, 0);
    patch(t, l_ms_back);
    emit(OP_LOAD, 5);
    emit(OP_PUSH, 128);
    emit(OP_ADD, 0);
    emit(OP_LOAD, 4);
    emit(OP_LOADGI, 0);
    emit(OP_STOREGI, 0);
    emit(OP_LOAD, 5);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 5);
    emit(OP_LOAD, 4);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 4);
    jump(OP_JMP, l_ms_right);
    place(l_ms_back);
    emit(OP_PUSH, 0);
    emit(OP_STORE, 6);
    place(l_ms_mb);
    emit(OP_LOAD, 6);
    emit(OP_LOAD, 5);
    emit(OP_LT, 0);
    t = emit(OP_JZ, 0);
    patch(t, l_ms_done);
    emit(OP_LOAD, 0);
    emit(OP_LOAD, 6);
    emit(OP_ADD, 0);
    emit(OP_LOAD, 6);
    emit(OP_PUSH, 128);
    emit(OP_ADD, 0);
    emit(OP_LOADGI, 0);
    emit(OP_STOREGI, 0);
    emit(OP_LOAD, 6);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 6);
    jump(OP_JMP, l_ms_mb);
    place(l_ms_done);
    emit(OP_RET, 0);

    /* ---------------- sum of squares 1..100; locals i,sum ---------------- */
    place(l_sq);
    emit_zeros(2);
    emit(OP_PUSH, 0);
    emit(OP_STORE, 0);
    emit(OP_PUSH, 0);
    emit(OP_STORE, 1);
    place(l_sq_loop);
    emit(OP_LOAD, 0);
    emit(OP_PUSH, 100);
    emit(OP_GT, 0);
    t = emit(OP_JNZ, 0);
    patch(t, l_sq_done);
    emit(OP_LOAD, 1);
    emit(OP_LOAD, 0);
    emit(OP_LOAD, 0);
    emit(OP_MUL, 0);
    emit(OP_ADD, 0);
    emit(OP_STORE, 1);
    emit(OP_LOAD, 0);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 0);
    jump(OP_JMP, l_sq_loop);
    place(l_sq_done);
    emit(OP_LOAD, 1);
    emit(OP_RETVAL, 0);
    emit(OP_RET, 0);

    /* ---------------- gcd(a,b); local t ---------------- */
    place(l_gcd);
    emit_zeros(1);
    place(l_gcd_loop);
    emit(OP_LOAD, 1);
    emit(OP_PUSH, 0);
    emit(OP_EQ, 0);
    t = emit(OP_JNZ, 0);
    patch(t, l_gcd_done);
    emit(OP_LOAD, 0);
    emit(OP_LOAD, 1);
    emit(OP_MOD, 0);
    emit(OP_STORE, 2);
    emit(OP_LOAD, 1);
    emit(OP_STORE, 0);
    emit(OP_LOAD, 2);
    emit(OP_STORE, 1);
    jump(OP_JMP, l_gcd_loop);
    place(l_gcd_done);
    emit(OP_LOAD, 0);
    emit(OP_RETVAL, 0);
    emit(OP_RET, 0);

    /* ---------------- collatz max 1..200; locals n,steps,best,bestn,x --- */
    place(l_col);
    emit_zeros(5);
    emit(OP_PUSH, 1);
    emit(OP_STORE, 0);
    emit(OP_PUSH, 0);
    emit(OP_STORE, 2);
    emit(OP_PUSH, 0);
    emit(OP_STORE, 3);
    place(l_col_next);
    emit(OP_LOAD, 0);
    emit(OP_PUSH, 200);
    emit(OP_GT, 0);
    t = emit(OP_JNZ, 0);
    patch(t, l_col_done);
    emit(OP_LOAD, 0);
    emit(OP_STORE, 4);
    emit(OP_PUSH, 0);
    emit(OP_STORE, 1);
    place(l_col_inner);
    emit(OP_LOAD, 4);
    emit(OP_PUSH, 1);
    emit(OP_EQ, 0);
    t = emit(OP_JNZ, 0);
    patch(t, l_col_finish);
    emit(OP_LOAD, 4);
    emit(OP_PUSH, 2);
    emit(OP_MOD, 0);
    emit(OP_PUSH, 0);
    emit(OP_EQ, 0);
    t = emit(OP_JNZ, 0);
    patch(t, l_col_even);
    emit(OP_LOAD, 4);
    emit(OP_PUSH, 3);
    emit(OP_MUL, 0);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 4);
    emit(OP_LOAD, 1);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 1);
    jump(OP_JMP, l_col_inner);
    place(l_col_even);
    emit(OP_LOAD, 4);
    emit(OP_PUSH, 2);
    emit(OP_DIV, 0);
    emit(OP_STORE, 4);
    emit(OP_LOAD, 1);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 1);
    jump(OP_JMP, l_col_inner);
    place(l_col_finish);
    emit(OP_LOAD, 1);
    emit(OP_LOAD, 2);
    emit(OP_GT, 0);
    t = emit(OP_JZ, 0);
    patch(t, l_col_nobest);
    emit(OP_LOAD, 1);
    emit(OP_STORE, 2);
    emit(OP_LOAD, 0);
    emit(OP_STORE, 3);
    place(l_col_nobest);
    emit(OP_LOAD, 0);
    emit(OP_PUSH, 1);
    emit(OP_ADD, 0);
    emit(OP_STORE, 0);
    jump(OP_JMP, l_col_next);
    place(l_col_done);
    emit(OP_LOAD, 3);
    emit(OP_STOREG, 200);
    emit(OP_LOAD, 2);
    emit(OP_RETVAL, 0);
    emit(OP_RET, 0);

    resolve_patches();
}

int main(void)
{
    rw_out("__MINICC_BEGIN__\n");
    build_program();
    vm_run();
    rw_out("VM|N|%d|marks=%d\n", g_ncode, out_count);
    rw_out("__MINICC_END__\n");
    return 0;
}
