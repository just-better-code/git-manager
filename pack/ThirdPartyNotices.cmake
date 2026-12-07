if(APPLE OR WIN32)
  set(notice_dir "${RESOURCES_DIR}/licenses")
else()
  set(notice_dir "${CMAKE_INSTALL_DATADIR}/doc/git-manager")
endif()

install(FILES "${CMAKE_SOURCE_DIR}/docs/THIRD-PARTY.md"
        DESTINATION "${notice_dir}" COMPONENT "${GITTYUP_NAME}")
install(DIRECTORY "${CMAKE_SOURCE_DIR}/licenses/"
        DESTINATION "${notice_dir}/licenses" COMPONENT "${GITTYUP_NAME}")

function(install_dependency_notices name directory)
  foreach(notice IN LISTS ARGN)
    install(FILES "${directory}/${notice}"
            DESTINATION "${notice_dir}/licenses/${name}"
            COMPONENT "${GITTYUP_NAME}")
  endforeach()
endfunction()

set(dep "${CMAKE_SOURCE_DIR}/dep")
install_dependency_notices(lexilla "${dep}/scintilla/lexilla" License.txt)
install_dependency_notices(scintillua "${dep}/scintilla/scintillua" LICENSE)
include(FetchContent)
FetchContent_GetProperties(scintilla SOURCE_DIR scintilla_source)
install_dependency_notices(scintilla "${scintilla_source}" License.txt)

if(NOT USE_SYSTEM_LIBGIT2)
  install_dependency_notices(libgit2 "${dep}/libgit2/libgit2" AUTHORS COPYING)
  install_dependency_notices(pcre "${dep}/libgit2/libgit2/deps/pcre" COPYING)
endif()
if(NOT USE_SYSTEM_CMARK)
  install_dependency_notices(cmark "${dep}/cmark/cmark" COPYING)
endif()
if(NOT HUNSPELL_FOUND AND NOT USE_SYSTEM_HUNSPELL)
  install_dependency_notices(hunspell "${dep}/hunspell/hunspell"
                            license.hunspell license.myspell
                            COPYING COPYING.LESSER COPYING.MPL)
endif()
if(NOT USE_SYSTEM_GIT)
  install_dependency_notices(git "${dep}/git/git" COPYING)
endif()
if(NOT USE_SYSTEM_LIBSSH2)
  install_dependency_notices(libssh2 "${dep}/libssh2/libssh2" COPYING)
endif()
if(NOT USE_SYSTEM_OPENSSL)
  install_dependency_notices(openssl "${dep}/openssl/openssl" LICENSE.txt)
endif()
