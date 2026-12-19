#
# CSKY 架构层构建
#

if(CONFIG_BIG_ENDIAN)
	set_property(GLOBAL PROPERTY PROPERTY_OUTPUT_FORMAT "elf32-bigncsky")
else()
	set_property(GLOBAL PROPERTY PROPERTY_OUTPUT_FORMAT "elf32-csky-little")
endif()

add_subdirectory(core)
zephyr_include_directories(include)
