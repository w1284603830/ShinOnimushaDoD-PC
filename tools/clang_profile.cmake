# tools/build_clang.ps1 -Mode use: included at the end of the top-level project() call
# (CMAKE_PROJECT_PS2RetroX_INCLUDE), so the profile reaches the project's own targets only. In CMAKE_<LANG>_FLAGS it
# would also reach CMake's compiler checks, which compile in other folders where the profile's relative name (see
# build_clang.ps1: no spaces or non-ASCII characters in compiler flags) does not resolve.
if(DOD_PROFILE_USE)
    add_compile_options("-fprofile-instr-use=${DOD_PROFILE_USE}")
endif()
