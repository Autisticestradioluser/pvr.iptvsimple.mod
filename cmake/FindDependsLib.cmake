# FindDependsLib.cmake
# Resolves an addon depends library from ADDON_DEPENDS_PATH for a specific ABI,
# and fails at configure time with an actionable message rather than at link time.
#
# NOT CURRENTLY USED: nothing includes this file yet. Findlzma.cmake and
# Findpugixml.cmake are the intended consumers and both exist at the repo root,
# tracked and live (CMakeLists.txt does find_package(lzma) and find_package(pugixml)),
# but neither includes this. Adopting it there is the obvious next step.
#
# Committed rather than left untracked because CLAUDE.md requires build
# infrastructure to live in history, not in the working tree where a git clean or
# a force-push takes it silently.
#
# Usage:
#   find_depends_lib(LZMA lzma.h liblzma.a)
#   find_depends_lib(PUGIXML pugixml.hpp libpugixml.a)
macro(find_depends_lib prefix header_file lib_file)
  set(_depends_path "${ADDON_DEPENDS_PATH}")
  if(NOT _depends_path)
    set(_depends_path "${CMAKE_PREFIX_PATH}")
  endif()

  # Lowercase alias for the imported target name (e.g. 'lzma', 'pugixml')
  string(TOLOWER "${prefix}" _target_name)

  set(${prefix}_INCLUDE_DIR "${_depends_path}/include")
  set(${prefix}_LIBRARY "${_depends_path}/lib/${lib_file}")

  if(${prefix}_INCLUDE_DIR AND EXISTS "${${prefix}_INCLUDE_DIR}/${header_file}" AND
     ${prefix}_LIBRARY AND EXISTS "${${prefix}_LIBRARY}")
    if(NOT ${prefix}_INCLUDE_DIRS)
      set(${prefix}_INCLUDE_DIRS ${${prefix}_INCLUDE_DIR})
    endif()
    if(NOT ${prefix}_LIBRARIES)
      set(${prefix}_LIBRARIES ${${prefix}_LIBRARY})
    endif()
    add_library(${_target_name} STATIC IMPORTED)
    set_target_properties(${_target_name} PROPERTIES
      IMPORTED_LOCATION ${${prefix}_LIBRARY}
      INTERFACE_INCLUDE_DIRECTORIES ${${prefix}_INCLUDE_DIRS}
    )
    set(${prefix}_FOUND TRUE)
  else()
    message(FATAL_ERROR
      "${prefix} not found under ADDON_DEPENDS_PATH='${_depends_path}'.\n"
      "  Looking for: include/${header_file} and lib/${lib_file}\n"
      "  Check that the addon depends for this ABI were built and are visible\n"
      "  at the expected ADDON_DEPENDS_PATH.")
  endif()

  mark_as_advanced(${prefix}_INCLUDE_DIRS ${prefix}_LIBRARIES)
endmacro()
