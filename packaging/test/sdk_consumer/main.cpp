#include <hotvane/hotvane.h>

#include <chrono>
#include <thread>

int main() {
  for (uint64_t frame = 0; frame < 10; ++frame) {
    HOTVANE_FRAME("Main", frame);
    HOTVANE_SCOPE("Consumer.Work");
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return 0;
}
