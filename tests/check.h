/**
 * check.h: minimal unit-test helpers shared by the host tests in tests/.
 * Each test program includes it once: CHECK() counts every check and prints file:line and a
 * message for each failure; check_report() prints the totals and returns the exit code.
 */
#ifndef CHECK_H
#define CHECK_H

#include <stdio.h>

static int check_count;
static int check_failures;

#define CHECK(cond, ...)                                    \
  do                                                        \
  {                                                         \
    check_count++;                                          \
    if (!(cond))                                            \
    {                                                       \
      check_failures++;                                     \
      printf("FAIL %s:%d: ", __FILE__, __LINE__);           \
      printf(__VA_ARGS__);                                  \
      printf("\n");                                         \
    }                                                       \
  } while (0)

/* Print "N checks, M failures" and return 0 if everything passed, 1 otherwise. */
static inline int check_report(void)
{
  printf("%d checks, %d failures\n", check_count, check_failures);
  return (check_failures == 0) ? 0 : 1;
}

#endif /* CHECK_H */
