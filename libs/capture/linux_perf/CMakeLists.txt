# LinuxPerfBackend (WP-70): perf_event_open sampling, spool, conversion to .hotvane. Linux only; included from
# libs/capture/CMakeLists.txt.
find_package(Threads REQUIRED)
hotvane_add_library(capture_linux_perf
  SOURCES drain.cpp launch.cpp linux_perf_backend.cpp live_source.cpp perf_converter.cpp perf_records.cpp perf_system.cpp
          proc_snapshot.cpp retention.cpp ring_buffer.cpp sched_format.cpp sched_setup.cpp spool.cpp
  PUBLIC_DEPS hotvane::capture hotvane::core hotvane::trace Threads::Threads
  PRIVATE_DEPS hotvane::symbols nlohmann_json::nlohmann_json)
