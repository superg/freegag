add_executable(flc_animation_tool
  main.cpp
  custom_codec.h
)
target_include_directories(flc_animation_tool PRIVATE ${PROJECT_SOURCE_DIR}/src)

install(TARGETS flc_animation_tool DESTINATION ".")

if(BUILD_TESTING)
  add_test(NAME flc_animation_tool_self_test COMMAND flc_animation_tool self-test)
endif()
