set(CMAKE_AUTOUIC ON)

set(ui_files
    ApplyDialog.ui
    SaveDialog.ui)

set(sources
    ApplyDialog.cpp ApplyDialog.h
    Filter.cpp Filter.h
    ImageView.cpp ImageView.h
    OcrEngine.cpp OcrEngine.h
    OptionsWidget.cpp OptionsWidget.h
    SaveDialog.cpp SaveDialog.h
    SequenceAnalyzer.cpp SequenceAnalyzer.h
    Settings.cpp Settings.h
    Task.cpp Task.h)

add_library(page_number STATIC ${sources} ${ui_files})
target_link_libraries(page_number PUBLIC core)

translation_sources(scantailor ${sources} ${ui_files})
