set(sources Filter.cpp Filter.h PageWarp.cpp PageWarp.h)

add_library(dewarp_stage STATIC ${sources})
target_link_libraries(dewarp_stage PUBLIC core dewarping)
translation_sources(scantailor ${sources})
