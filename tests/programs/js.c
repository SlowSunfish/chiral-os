/* Runs JavaScript with JavaScriptCore, the engine inside WebKit and Safari. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef const void *P; typedef void *C; typedef void *S;
extern C JSGlobalContextCreate(P); extern S JSStringCreateWithUTF8CString(const char *); extern P JSEvaluateScript(C, S, void *, S, int, P *);
extern S JSValueToStringCopy(C, P, P *); extern size_t JSStringGetMaximumUTF8CStringSize(S), JSStringGetUTF8CString(S, char *, size_t);
extern P JSObjectMakeFunctionWithCallback(C, S, P (*)(C, void *, void *, size_t, const P *, P *)); extern void *JSContextGetGlobalObject(C); extern void JSObjectSetProperty(C, void *, S, P, unsigned, P *);
extern P JSValueMakeUndefined(C); extern void JSGarbageCollect(C);
static void show(C c, P v) { S s = JSValueToStringCopy(c, v, 0); if (!s) return; size_t n = JSStringGetMaximumUTF8CStringSize(s); char *b = malloc(n); JSStringGetUTF8CString(s, b, n); fputs(b, stdout); free(b); }
static P print(C c, void *f, void *t, size_t n, const P *a, P *e) { for (size_t i = 0; i < n; i++) { if (i) putchar(' '); show(c, a[i]); } putchar('\n'); return JSValueMakeUndefined(c); }
int main(int n, char **v) {
    if (n < 2) { puts("js FILE.js, or js -e CODE"); return 1; }
    setenv("JSC_useJIT", "0", 1); setenv("JSC_useConcurrentGC", "0", 1); setenv("JSC_numberOfGCMarkers", "1", 1);
    static char code[1 << 20];
    if (!strcmp(v[1], "-e")) for (int i = 2; i < n; i++) { strcat(code, v[i]); strcat(code, " "); }
    else { FILE *f = fopen(v[1], "r"); if (!f) { printf("no file %s\n", v[1]); return 1; } code[fread(code, 1, sizeof code - 1, f)] = 0; fclose(f); }
    C c = JSGlobalContextCreate(0);
    S name = JSStringCreateWithUTF8CString("print");
    JSObjectSetProperty(c, JSContextGetGlobalObject(c), name, JSObjectMakeFunctionWithCallback(c, name, print), 0, 0);
    P wrong = 0, r = JSEvaluateScript(c, JSStringCreateWithUTF8CString(code), 0, 0, 1, &wrong);
    if (wrong) { printf("Error: "); show(c, wrong); putchar('\n'); fflush(stdout); _Exit(1); }
    show(c, r); putchar('\n'); fflush(stdout); _Exit(0);
}
