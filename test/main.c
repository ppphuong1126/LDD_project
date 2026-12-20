#include <stdio.h>

int run_functional_tests(void);
int run_hold_test(void);
int run_stress_test(void);

int main(void)
{
    int result = 0;

    printf("\nTEST 1: FUNCTIONAL\n");
    if (run_functional_tests() != 0)
        result = 1;

    printf("\nTEST 2: HOLD\n");
    if (run_hold_test() != 0)
        result = 1;

    printf("\nTEST 3: STRESS\n");
    if (run_stress_test() != 0)
        result = 1;

    printf("\nFINAL RESULT\n");
    printf("%s\n", result == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");

    return result;
}