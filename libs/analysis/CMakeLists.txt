hotvane_add_library(analysis
  SOURCES aggregation.cpp attribution.cpp fibers.cpp frames.cpp function_registry.cpp instances.cpp instructions.cpp lines.cpp locks.cpp lod.cpp query_cache.cpp query_executor.cpp
          scope_blend.cpp scope_pairing.cpp stats.cpp
          thread_states.cpp wait_reasons.cpp
  PUBLIC_DEPS hotvane::core hotvane::trace hotvane::model hotvane::symbols)
