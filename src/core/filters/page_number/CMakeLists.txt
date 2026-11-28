set(sources
    Filter.cpp Filter.h
    ImageView.cpp ImageView.h
    OcrEngine.cpp OcrEngine.h
    OptionsWidget.cpp OptionsWidget.h
    SequenceAnalyzer.cpp SequenceAnalyzer.h
    Settings.cpp Settings.h
    Task.cpp Task.h)

add_library(page_number STATIC ${sources})
target_link_libraries(page_number PUBLIC core)

translation_sources(scantailor ${sources})
