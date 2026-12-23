#include "../kernel/kernel.h"

/* calc: each level of precedence is one function that calls the next. */
static const char *calc_at, *calc_error;
static long sum(void);
static void skip(void) { while (*calc_at == ' ') calc_at++; }
static long atom(void) {
    skip();
    if (*calc_at == '-') { calc_at++; return (long)-(u64)atom(); }
    if (*calc_at == '(') {
        calc_at++;
        long v = sum();
        skip();
        if (*calc_at == ')') calc_at++; else calc_error = "missing )";
        return v;
    }
    if (*calc_at < '0' || *calc_at > '9') { calc_error = "expected a number"; return 0; }
    u64 v = 0;
    while (*calc_at >= '0' && *calc_at <= '9') v = v * 10 + (*calc_at++ - '0');
    return (long)v;
}
static long product(void) {
    long v = atom();
    for (;;) {
        skip();
        char op = *calc_at;
        if (op != '*' && op != '/' && op != '%') return v;
        calc_at++;
        long r = atom();
        if (op == '*') v = (long)((u64)v * (u64)r);
        else if (!r) { if (!calc_error) calc_error = "cannot divide by zero"; return 0; }
        else if (r == -1) v = op == '/' ? (long)-(u64)v : 0;
        else v = op == '/' ? v / r : v % r;
    }
}
static long sum(void) {
    long v = product();
    for (;;) {
        skip();
        char op = *calc_at;
        if (op != '+' && op != '-') return v;
        calc_at++;
        long r = product();
        v = (long)(op == '+' ? (u64)v + (u64)r : (u64)v - (u64)r);
    }
}
bool calc_answer(const char *text, long *out) {     /* for the desktop's search */
    calc_at = text; calc_error = NULL;
    *out = sum();
    skip();
    return !calc_error && !*calc_at;
}
static void cmd_calc(char *a) {
    calc_at = a; calc_error = NULL;
    long v = sum();
    if (!calc_error && *calc_at) calc_error = "I don't understand the end of that";
    if (calc_error) error("calc", calc_error); else kprintf("%ld\n", v);
}
COMMAND(calc, "calc 2*(3+4)", "whole-number calculator", cmd_calc);
