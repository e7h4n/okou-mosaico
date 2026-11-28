idf_component_register(
    SRCS "md4c.c"
    INCLUDE_DIRS "."
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-maybe-uninitialized)
