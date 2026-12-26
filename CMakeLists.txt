cmake_minimum_required(VERSION 3.24)
project(w810i VERSION 0.1.0 LANGUAGES C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)
# SDL собирается статически: рядом с программой не нужны чужие библиотеки
set(SDL_SHARED OFF CACHE BOOL "")
set(SDL_STATIC ON CACHE BOOL "")
set(SDL_TEST_LIBRARY OFF CACHE BOOL "")
set(SDL_INSTALL OFF CACHE BOOL "")
set(SDL_X11_XTEST OFF CACHE BOOL "") # на Linux меньше пакетов для сборки
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.22 GIT_SHALLOW ON)
FetchContent_Declare(cjson GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git GIT_TAG v1.7.19 GIT_SHALLOW ON
                     SOURCE_SUBDIR none)  # нужен один файл, его CMakeLists не используем
FetchContent_MakeAvailable(SDL3 cjson)
add_library(cjson STATIC ${cjson_SOURCE_DIR}/cJSON.c)
target_include_directories(cjson PUBLIC ${cjson_SOURCE_DIR})

add_library(phonecore STATIC src/w810i/keys.c src/w810i/proc.c src/w810i/emulator.c)
target_include_directories(phonecore PUBLIC include)
target_link_libraries(phonecore PUBLIC SDL3::SDL3-static cjson)
target_compile_definitions(phonecore PRIVATE
  FIRMWARE_PY="${CMAKE_CURRENT_SOURCE_DIR}/scripts/firmware.py")
add_executable(w810phone WIN32 src/main.c src/w810i/text.c)
if(WIN32) # значок файла .exe; SDL берёт его и для окна
  enable_language(RC)
  target_sources(w810phone PRIVATE res/icon.rc)
  set_source_files_properties(res/icon.rc PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/res/icon.ico)
endif()
target_link_libraries(w810phone PRIVATE phonecore)
add_executable(test_phone test/test_phone.c)
target_link_libraries(test_phone PRIVATE phonecore)
foreach(t phonecore w810phone test_phone)
  if(NOT MSVC)
    target_compile_options(${t} PRIVATE -Wall -Wextra)
  endif()
endforeach()
if(MINGW)
  target_link_options(w810phone PRIVATE -static)
  target_link_options(test_phone PRIVATE -static)
endif()
add_custom_command(TARGET w810phone POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory
  ${CMAKE_CURRENT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:w810phone>/assets)

enable_testing()
add_test(NAME phone COMMAND test_phone)
set_tests_properties(phone PROPERTIES TIMEOUT 30)
