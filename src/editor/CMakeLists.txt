add_library(editor TextEditor.cpp DiffChecks.cpp)

target_link_libraries(editor lexilla scintilla scintillua ui git)

set_target_properties(editor PROPERTIES AUTOMOC ON)
