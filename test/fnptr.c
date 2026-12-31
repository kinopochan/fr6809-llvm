/* 構造体の中の関数ポインタ (pr34456 から) */
int printf(const char *, ...);
struct s { int elt; int (*cmp)(int); };
int neg(int x) { return -x; }
struct s array[2] = { { 1, neg }, { -1, neg } };
__attribute__((noinline)) int call(const void *x) { const struct s *p = x; int (*c)(int) = p->cmp; return c(p->elt); }
__attribute__((noinline)) int viaf(int (*f)(const void *), const void *x) { return f(x); }
int main(void)
{
  int a = call(&array[0]), b = call(&array[1]), c = viaf(call, &array[1]);
  printf("%d %d %d %lx %lx ", a, b, c, (long)neg, (long)call);
  return !(a == -1 && b == 1 && c == 1);
}
