/* io.c -- 走らせる機械に触る所。番地は github.com/kinopochan/fr6809 の emu と sim/tb_run.sv の約束。ほかの機械で使うなら、ここを書きかえる */
#include <stdio.h>
#include <stdlib.h>
#define IO ((volatile unsigned char *)0x0FFF1F00UL)                      /* 物理ページ $FFF1 = I/O */
unsigned char *kx_heap_lo = (unsigned char *)0x00400000UL, *kx_heap_hi = (unsigned char *)0x00C00000UL;      /* malloc の置き場 */
void *__kx_bigsp = (void *)0x01000000UL;                                 /* 4KB 以上のローカル配列の置き場 (下へ伸びる) */
struct kx_file { int n; };
static struct kx_file con;
FILE *const stdin = &con, *const stdout = &con, *const stderr = &con;
int putchar(int c) { IO[0] = (unsigned char)c; return (unsigned char)c; }
int fputc(int c, FILE *f) { (void)f; return putchar(c); }
int fputs(const char *s, FILE *f) { (void)f; while (*s) putchar(*s++); return 0; }
int puts(const char *s) { fputs(s, stdout); putchar('\n'); return 0; }
size_t fwrite(const void *p, size_t w, size_t n, FILE *f) { const char *c = p; size_t i; (void)f; for (i = 0; i < w * n; i++) putchar(c[i]); return n; }
int fflush(FILE *f) { (void)f; return 0; }
static void (*fn[8])(void); static int nfn;
int atexit(void (*f)(void)) { if (nfn == 8) return -1; fn[nfn++] = f; return 0; }
void exit(int code) { while (nfn) fn[--nfn](); IO[1] = (unsigned char)code; for (;;) { } }
void abort(void) { puts("ABORT"); IO[1] = 134; for (;;) { } }
int main(int argc, char **argv);
void cmain(void) { static char *av[2] = { "prog", 0 }; exit(main(1, av)); }
