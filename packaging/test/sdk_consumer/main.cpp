#include <tachyon/tachyon.h>

#include <chrono>
#include <thread>

int main() {
  for (uint64_t frame = 0; frame < 10; ++frame) {
    TACHYON_FRAME("Main", frame);
    TACHYON_SCOPE("Consumer.Work");
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return 0;
}
