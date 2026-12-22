/* Shared library that deliberately lacks Hotvane_GetAPI (loader negative test). */
#if defined(_WIN32)
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
int hotvane_test_unrelated_symbol(void) {
  return 42;
}
