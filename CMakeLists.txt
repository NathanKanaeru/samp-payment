cmake_minimum_required(VERSION 3.15)

# CMP0091 (NEW sejak CMake 3.15): CMAKE_MSVC_RUNTIME_LIBRARY dihormati,
# dipakai di bawah untuk memilih runtime MSVC secara eksplisit.
cmake_policy(SET CMP0091 NEW)

project(samp-payment VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(QRIS_BUILD_TESTS "Build host tests (qris-tests)" OFF)

# ---------------------------------------------------------------------------
# Sumber plugin. Daftar eksplisit (bukan GLOB) supaya file baru yang lupa
# didaftarkan gagal keras saat configure, bukan diam-diam tidak ter-link.
# amxplugin2.cpp SENGAJA tidak ikut: isinya helper amx2.h (amx_PushAddress,
# amx_Redirect, ...). Tambahkan hanya bila src/ benar-benar memakainya.
# ---------------------------------------------------------------------------
set(QRIS_SOURCES
    src/main.cpp
    src/config.cpp
    src/crypto.cpp
    src/http_client.cpp
    src/providers.cpp
    src/midtrans_methods.cpp
    src/xendit_methods.cpp
    src/paypal.cpp
    src/stripe_nowpayments.cpp
    src/webhook_server.cpp
    src/manager.cpp
    src/qr_matrix.cpp
    # Vendored Nayuki QR Code generator (MIT, see header in the file).
    src/qrcodegen.cpp
    libs/sdk/amxplugin.cpp
)

# Di Windows PLUGIN_EXPORT hanya extern "C" (tanpa __declspec(dllexport)),
# jadi ekspor simbol butuh file .def bila main.cpp tidak menandai dllexport
# sendiri. Pakai src/plugin.def otomatis kalau file itu ada.
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/plugin.def")
    list(APPEND QRIS_SOURCES src/plugin.def)
endif()

add_library(qris SHARED ${QRIS_SOURCES})

target_include_directories(qris PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/libs/sdk
    ${CMAKE_CURRENT_SOURCE_DIR}/libs/sdk/amx
    ${CMAKE_CURRENT_SOURCE_DIR}/libs/json
)

# Definisi yang dituntut SDK SA-MP:
# - plugincommon.h: #error bila tidak ada WIN32/LINUX/FREEBSD.
# - amx.h: HAVE_STDINT_H agar uint16_t/uint32_t/uint64_t diambil dari
#   <stdint.h> (MSVC lama tidak mendefinisikannya sendiri).
target_compile_definitions(qris PRIVATE HAVE_STDINT_H)

find_package(Threads REQUIRED)
target_link_libraries(qris PRIVATE Threads::Threads)

if(UNIX AND NOT APPLE)
    target_compile_definitions(qris PRIVATE LINUX)

    # OpenSSL hanya di Linux (HTTPS + HMAC/SHA256). Di Windows tugas itu
    # dipegang WinHTTP + BCrypt, jadi find_package tidak dijalankan di sana
    # (runner Windows CI tidak memasang OpenSSL).
    # OPENSSL_ROOT_DIR harus menunjuk lib i386 saat build -m32, lihat
    # .github/workflows/build.yml.
    find_package(OpenSSL REQUIRED)
    target_link_libraries(qris PRIVATE OpenSSL::SSL OpenSSL::Crypto)

    # Sembunyikan semua simbol kecuali PLUGIN_EXPORT (visibility default).
    set_target_properties(qris PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    target_compile_options(qris PRIVATE -Wall -Wextra)

    # Runtime C/C++ statis: host server SA-MP/open.mp sering tidak punya
    # libstdc++ versi yang sama dengan mesin build. Aman di sini karena
    # tidak ada dependensi C++ lain yang di-link dinamis. OpenSSL tetap
    # dinamis (libssl3/libcrypto3 i386 harus ada di host).
    target_link_options(qris PRIVATE
        -static-libgcc
        -static-libstdc++
        # Gagal saat link, bukan saat server memuat .so, bila ada simbol
        # tak terdefinisi (mis. amx_* yang belum terdaftar).
        "LINKER:--no-undefined"
        # Static libstdc++ would otherwise export thousands of symbols;
        # only the PLUGIN_EXPORT entry points may be dynamic.
        "LINKER:--exclude-libs,ALL"
    )
    set_target_properties(qris PROPERTIES
        BUILD_RPATH "$ORIGIN"
        INSTALL_RPATH "$ORIGIN"
    )
elseif(WIN32)
    target_compile_definitions(qris PRIVATE
        WIN32
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
        # WinHTTP + BCrypt butuh Vista ke atas; 0x0601 = Windows 7.
        _WIN32_WINNT=0x0601
    )
    target_link_libraries(qris PRIVATE winhttp ws2_32 bcrypt)
    if(MSVC)
        target_compile_options(qris PRIVATE /W4 /permissive- /MP /utf-8)
    endif()
endif()

# Runtime MSVC: /MT (statis, /MTd untuk Debug). Dipilih statis karena
# semua dependensi Windows adalah DLL sistem (winhttp/ws2_32/bcrypt),
# jadi qris.dll tidak menuntut VC++ Redistributable di mesin server.
# Konsekuensi: jangan campur dengan library pihak ketiga /MD.
if(MSVC)
    set_property(TARGET qris PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Hasil akhir: <build>/artifact/plugins/qris.so | qris.dll (tanpa prefix
# "lib"). Generator $<1:...> menekan subdirektori per-config (Debug/
# Release) pada generator multi-config seperti Visual Studio.
set_target_properties(qris PROPERTIES
    PREFIX ""
    OUTPUT_NAME "qris"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/artifact/plugins>"
    LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/artifact/plugins>"
    ARCHIVE_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/artifact/plugins>"
)

# ---------------------------------------------------------------------------
# Host tests: semua src/*.cpp KECUALI src/main.cpp (entry point plugin),
# plus amxplugin.cpp supaya simbol amx_*/pAMXFunctions yang dirujuk
# manager.cpp tetap terdefinisi saat link executable.
# ---------------------------------------------------------------------------
if(QRIS_BUILD_TESTS)
    enable_testing()

    set(QRIS_TEST_SOURCES ${QRIS_SOURCES})
    list(REMOVE_ITEM QRIS_TEST_SOURCES src/main.cpp src/plugin.def)

    add_executable(qris-tests tests/test_main.cpp tests/test_payment.cpp ${QRIS_TEST_SOURCES})

    target_include_directories(qris-tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/sdk
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/sdk/amx
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/json
        ${CMAKE_CURRENT_SOURCE_DIR}/tests
    )
    target_compile_definitions(qris-tests PRIVATE HAVE_STDINT_H)
    target_link_libraries(qris-tests PRIVATE Threads::Threads)

    if(UNIX AND NOT APPLE)
        target_compile_definitions(qris-tests PRIVATE LINUX)
        target_link_libraries(qris-tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        target_compile_options(qris-tests PRIVATE -Wall -Wextra)
        target_link_options(qris-tests PRIVATE -static-libgcc -static-libstdc++)
    elseif(WIN32)
        target_compile_definitions(qris-tests PRIVATE
            WIN32
            _CRT_SECURE_NO_WARNINGS
            NOMINMAX
            _WIN32_WINNT=0x0601
        )
        target_link_libraries(qris-tests PRIVATE winhttp ws2_32 bcrypt)
        if(MSVC)
            target_compile_options(qris-tests PRIVATE /W4 /permissive- /MP /utf-8)
            set_property(TARGET qris-tests PROPERTY
                MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        endif()
    endif()

    set_target_properties(qris-tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/artifact>"
    )

    add_test(NAME qris-tests COMMAND qris-tests)
endif()
