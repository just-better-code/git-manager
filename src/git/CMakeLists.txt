add_library(
  git
  AnnotatedCommit.cpp
  Blame.cpp
  BisectWorkflow.cpp
  Blob.cpp
  Branch.cpp
  BranchCleanup.cpp
  BranchDeletion.cpp
  Command.cpp
  Commit.cpp
  CommitHooks.cpp
  CommitScope.cpp
  ConflictSolverState.cpp
  Config.cpp
  Diff.cpp
  DiscardWorkflow.cpp
  Filter.cpp
  FilterList.cpp
  GitFlow.cpp
  GitFlowContext.cpp
  Hunk.cpp
  HistoricalChanges.cpp
  Id.cpp
  Index.cpp
  IndexEditorState.cpp
  InteractiveRebase.cpp
  NativeReplay.cpp
  Object.cpp
  Patch.cpp
  PullRebase.cpp
  Rebase.cpp
  ReflogRecovery.cpp
  RewordCommit.cpp
  ResetWorkflow.cpp
  Reference.cpp
  Remote.cpp
  Repository.cpp
  Result.cpp
  RevWalk.cpp
  SelectiveStash.cpp
  Signature.cpp
  Submodule.cpp
  SubtreeDiscovery.cpp
  SubtreeWorkflow.cpp
  Tag.cpp
  TagRef.cpp
  Tree.cpp
  UndoLastCommit.cpp
  UndoIndexRecovery.cpp
  WorkingFileOperations.cpp
  Worktrees.cpp
  WorkingTreeFiles.cpp)

if(USE_SYSTEM_LIBGIT2)
  target_link_libraries(git ${LIBGIT2_LIBRARIES} gittyupUtil Qt6::Core
                        Qt6::Network)
else()
  # we need both libgit2package and libgit2 otherwise we can't find the header
  # files
  target_link_libraries(git libgit2package libgit2 gittyupUtil Qt6::Core
                        Qt6::Network)
endif()

set_target_properties(git PROPERTIES AUTOMOC ON)
target_include_directories(git PRIVATE ${LIBSSH2_INCLUDE_DIRS})
