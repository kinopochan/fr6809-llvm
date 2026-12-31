/* 構造体 (int と関数ポインタ) の並べ替え。比べる側が構造体の中の関数を呼ぶ (pr34456 から) */
#include <stdlib.h>
int printf(const char *, ...);
struct s { int elt; int (*cmp)(int); };
int neg(int x) { return -x; }
struct s a[4] = { { 1, neg }, { -1, neg }, { 5, neg }, { 3, neg } };
static int n;
static int cmp(const void *x, const void *y) { const struct s *p = x, *q = y; if (n++ < 9) printf("%d,%d ", p->elt, q->elt); return p->cmp(p->elt) - q->cmp(q->elt); }
int main(void) { int i; qsort(a, 4, sizeof a[0], cmp); for (i = 0; i < 4; i++) printf("%d:%lx ", a[i].elt, (long)a[i].cmp); return !(a[0].elt == 5 && a[1].elt == 3 && a[2].elt == 1 && a[3].elt == -1); }
