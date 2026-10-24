add_library(tools EditTool.cpp ExternalTool.cpp ShowTool.cpp)

target_link_libraries(tools conf git Qt6::Gui util)

set_target_properties(tools PROPERTIES AUTOMOC ON)
