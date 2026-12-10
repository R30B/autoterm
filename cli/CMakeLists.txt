add_executable(autoterm main.cpp)

target_link_libraries(autoterm PRIVATE
    autoterm_lib
    CLI11::CLI11
)
