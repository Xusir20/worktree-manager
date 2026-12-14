add_executable(test_worktree_core
    test_worktree_core.cpp
)

target_link_libraries(test_worktree_core PRIVATE
    wt_core
    Qt6::Test
)

add_test(NAME test_worktree_core COMMAND test_worktree_core)
