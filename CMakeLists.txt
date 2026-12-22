cmake_minimum_required(VERSION 3.20)
project(OdblokujPDF LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

find_package(qpdf CONFIG REQUIRED)
add_executable(OdblokujPDF WIN32 main.cpp)
target_compile_definitions(OdblokujPDF PRIVATE UNICODE _UNICODE)

if(MSVC)
    target_compile_options(OdblokujPDF PRIVATE
        /utf-8
        $<$<CONFIG:Release>:/O1>
        $<$<CONFIG:Release>:/Os>
        $<$<CONFIG:Release>:/Gy>
        $<$<CONFIG:Release>:/Gw>
        $<$<CONFIG:Release>:/GL>
    )
    target_link_options(OdblokujPDF PRIVATE
        $<$<CONFIG:Release>:/LTCG>
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
        $<$<CONFIG:Release>:/INCREMENTAL:NO>
    )
endif()

target_link_libraries(OdblokujPDF PRIVATE
    qpdf::libqpdf
    C:/vcpkg/installed/x64-windows-static/lib/libzs.lib
    comctl32 comdlg32 shell32 user32 gdi32
)
