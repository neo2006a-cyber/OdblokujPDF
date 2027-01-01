cmake_minimum_required(VERSION 3.20)
project(OdblokujPDF LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

find_package(ZLIB REQUIRED)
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

# Static qpdf may reference the zlib filename without a directory.
if(MSVC)
    target_link_directories(OdblokujPDF PRIVATE "$<TARGET_FILE_DIR:ZLIB::ZLIB>")
endif()

target_link_libraries(OdblokujPDF PRIVATE
    qpdf::libqpdf
    ZLIB::ZLIB
    comctl32 comdlg32 shell32 user32 gdi32
)
