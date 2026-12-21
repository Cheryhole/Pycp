# Shared, low-noise warning configuration for first-party C++ targets.
function(pycp_target_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /MP)
    else()
        target_compile_options(${target} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wno-unused-parameter
        )
    endif()
endfunction()
