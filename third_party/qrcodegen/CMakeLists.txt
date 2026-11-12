# Nayuki's QR Code generator, vendored: one static library. See README.SynapSYS.md.

# Third-party code is not held to the client's own warning flags; the
# hardening ones stay, as for MicroTeX.
get_property(_qrcodegen_options DIRECTORY PROPERTY COMPILE_OPTIONS)
list(REMOVE_ITEM _qrcodegen_options -Wall -Wextra -Wpedantic)
set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "${_qrcodegen_options}")
set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

add_library(qrcodegen STATIC qrcodegen.cpp qrcodegen.hpp)
target_include_directories(qrcodegen PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(qrcodegen PUBLIC cxx_std_17)
set_target_properties(qrcodegen PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(qrcodegen PRIVATE $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>)
