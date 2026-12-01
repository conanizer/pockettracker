# The FM patch files under `root` the app carries: every file of a format it reads, by path.
# In the build, the glob is checked again at every build, so a file added, removed or renamed here is
# picked up without re-running CMake by hand.
function(fm_preset_files out root)
    set(globs "")
    foreach(ext syx opm tfi dmp sbi ibk op2 wopl)
        list(APPEND globs "${root}/*.${ext}")
    endforeach()
    if(CMAKE_SCRIPT_MODE_FILE)
        file(GLOB_RECURSE found LIST_DIRECTORIES false ${globs})
    else()
        file(GLOB_RECURSE found LIST_DIRECTORIES false CONFIGURE_DEPENDS ${globs})
    endif()
    list(SORT found)
    set(${out} ${found} PARENT_SCOPE)
endfunction()
