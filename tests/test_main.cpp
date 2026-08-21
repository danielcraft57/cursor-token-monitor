#include <cstdio>
#include <cstdlib>

int run_token_tests();
int run_billing_tests();

int main() {
  int failed = 0;
  failed += run_token_tests();
  failed += run_billing_tests();
  if (failed == 0) {
    std::puts("ALL TESTS PASSED");
    return 0;
  }
  std::printf("%d TEST(S) FAILED\n", failed);
  return 1;
}
