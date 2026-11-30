set(sources
    Editor.cpp Editor.h
    Engine.cpp Engine.h
    Filter.cpp Filter.h
    Model.cpp Model.h
    Pdf.cpp Pdf.h)

add_library(document_ocr STATIC ${sources})
target_link_libraries(document_ocr PUBLIC core)
translation_sources(scantailor ${sources})
