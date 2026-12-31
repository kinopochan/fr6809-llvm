#ifndef KX_ASSERT_H
#define KX_ASSERT_H
#include <stdio.h>
#include <stdlib.h>
#define assert(e) ((e) ? (void)0 : (printf("assert %s:%d\n", __FILE__, __LINE__), exit(1)))
#endif
