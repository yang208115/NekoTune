cmake_minimum_required(VERSION 3.28)

# Recursively check business groups, keeping transport, storage, and platform APIs out of domain/application targets.
file(GLOB_RECURSE DOMAIN_FILES "${SOURCE_DIR}/backend/domain/*.h" "${SOURCE_DIR}/backend/domain/*.cpp")
foreach(PATH IN LISTS DOMAIN_FILES)
    file(READ "${PATH}" CONTENT)
    if(CONTENT MATCHES "#include [<\"][^\n]*(QJson|QSql|QNetwork|QMedia|QAudio|storage/|infrastructure/|ipc/|application/)")
        message(FATAL_ERROR "Domain dependency violation: ${PATH}")
    endif()
endforeach()
file(GLOB_RECURSE APPLICATION_FILES "${SOURCE_DIR}/backend/application/*.h" "${SOURCE_DIR}/backend/application/*.cpp")
foreach(PATH IN LISTS APPLICATION_FILES)
    file(READ "${PATH}" CONTENT)
    if(CONTENT MATCHES "#include [<\"][^\n]*(QJson|QSql|QNetwork|QMedia|QAudio|storage/|infrastructure/|ipc/)")
        message(FATAL_ERROR "Application dependency violation: ${PATH}")
    endif()
endforeach()
file(GLOB_RECURSE IPC_FILES "${SOURCE_DIR}/backend/ipc/*.h" "${SOURCE_DIR}/backend/ipc/*.cpp")
foreach(PATH IN LISTS IPC_FILES)
    file(READ "${PATH}" CONTENT)
    if(CONTENT MATCHES "#include [<\"][^\n]*(QSql|QMedia|QAudio|storage/|infrastructure/)")
        message(FATAL_ERROR "IPC dependency violation: ${PATH}")
    endif()
endforeach()
file(GLOB_RECURSE FRONTEND_FILES "${SOURCE_DIR}/frontend/qt-qml/src/controllers/*.h" "${SOURCE_DIR}/frontend/qt-qml/src/controllers/*.cpp"
    "${SOURCE_DIR}/frontend/qt-qml/src/wallpaper/*.h" "${SOURCE_DIR}/frontend/qt-qml/src/wallpaper/*.cpp")
foreach(PATH IN LISTS FRONTEND_FILES)
    file(READ "${PATH}" CONTENT)
    if(CONTENT MATCHES "#include [<\"][^\n]*(backend/|storage/|application/playback/|QSql|QMedia|QAudio)")
        message(FATAL_ERROR "Frontend dependency violation: ${PATH}")
    endif()
endforeach()

# The audio engine can include only ISO C++20 headers and its own checked files.
set(CXX20_HEADERS
    algorithm any array atomic barrier bit bitset cassert cctype cerrno cfenv cfloat charconv chrono cinttypes
    climits clocale cmath codecvt compare complex concepts condition_variable coroutine csetjmp csignal cstdarg
    cstddef cstdint cstdio cstdlib cstring ctime cuchar cwchar cwctype deque exception execution filesystem
    format forward_list fstream functional future initializer_list iomanip ios iosfwd iostream istream iterator
    latch limits list locale map memory memory_resource mutex new numbers numeric optional ostream queue random
    ranges ratio regex scoped_allocator semaphore set source_location span sstream stack stdexcept stop_token
    streambuf string string_view strstream syncstream system_error thread tuple type_traits typeindex typeinfo
    unordered_map unordered_set utility valarray variant vector version
    assert.h ctype.h errno.h fenv.h float.h inttypes.h limits.h locale.h math.h setjmp.h signal.h stdarg.h
    stddef.h stdint.h stdio.h stdlib.h string.h time.h uchar.h wchar.h wctype.h)
set(AUDIO_ENGINE_DIR "${SOURCE_DIR}/backend/audio_engine")
file(GLOB_RECURSE AUDIO_ENGINE_FILES LIST_DIRECTORIES FALSE "${AUDIO_ENGINE_DIR}/*")
set(PURE_DSP_SDK_HEADER "${SOURCE_DIR}/sdk/include/nekotune/sdk/dsp_provider.h")
list(APPEND AUDIO_ENGINE_FILES "${PURE_DSP_SDK_HEADER}")
foreach(PATH IN LISTS AUDIO_ENGINE_FILES)
    if(PATH STREQUAL "${AUDIO_ENGINE_DIR}/third_party/miniaudio.h")
        continue() # Pinned upstream platform adapter. Check all first-party includes below.
    endif()
    if(PATH MATCHES "/CMakeLists[.]txt$")
        continue()
    endif()
    file(READ "${PATH}" CONTENT)
    string(REPLACE "\\\n" "" CONTENT "${CONTENT}")
    string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " CONTENT "${CONTENT}")
    string(REGEX MATCHALL "(^|\n)[ \t]*(#[ \t]*(include_next|include|import)|(export[ \t]+)?import)([ \t<\"][^;\n]*)"
        DIRECTIVES "${CONTENT}")
    foreach(DIRECTIVE IN LISTS DIRECTIVES)
        if(DIRECTIVE MATCHES "include_next" OR NOT DIRECTIVE MATCHES "(include|import)[ \t]*[<\"]([^>\"]+)[>\"]")
            message(FATAL_ERROR "Audio engine dependency violation in ${PATH}: ${DIRECTIVE}")
        endif()
        set(HEADER "${CMAKE_MATCH_2}")
        if(HEADER IN_LIST CXX20_HEADERS AND DIRECTIVE MATCHES "<")
            continue()
        endif()
        if(HEADER STREQUAL "nekotune/sdk/dsp_provider.h" AND NOT PATH STREQUAL PURE_DSP_SDK_HEADER)
            continue() # The same check audits the SDK header itself.
        endif()
        if(HEADER MATCHES "^audio_engine/([a-zA-Z0-9_]+/)*[a-zA-Z0-9_.]+$")
            file(REAL_PATH "${AUDIO_ENGINE_DIR}/../${HEADER}" LOCAL_HEADER)
            if(LOCAL_HEADER IN_LIST AUDIO_ENGINE_FILES)
                continue()
            endif()
        endif()
        message(FATAL_ERROR "Audio engine dependency violation in ${PATH}: ${HEADER}")
    endforeach()
endforeach()
