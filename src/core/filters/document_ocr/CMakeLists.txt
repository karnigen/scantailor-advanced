set(sources
    ApplyDialog.cpp ApplyDialog.h
    Editor.cpp Editor.h
    Engine.cpp Engine.h
    Filter.cpp Filter.h
    Model.cpp Model.h
    OcrStore.cpp OcrStore.h
    OptionsWidget.cpp OptionsWidget.h
    Pdf.cpp Pdf.h)

add_library(document_ocr STATIC ${sources})
target_link_libraries(document_ocr PUBLIC core PRIVATE unofficial::sqlite3::sqlite3)
translation_sources(scantailor ${sources})
