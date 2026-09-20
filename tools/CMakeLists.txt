add_library(freegag_archive_content_index STATIC
  "archive_content_index.cpp"
  "archive_content_index.h"
)
target_include_directories(freegag_archive_content_index PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(freegag_archive_content_index PUBLIC cxx_std_23)

add_subdirectory(cdf_archive_tool)
add_subdirectory(flc_animation_tool)
add_subdirectory(sfs_archive_tool)
add_subdirectory(xtet_resource_extractor)
