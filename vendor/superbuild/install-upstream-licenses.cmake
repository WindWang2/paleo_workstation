cmake_minimum_required(VERSION 3.28)

# Copy the license/copyright evidence of one source-built dependency into the
# redistributable prefix.  This is intentionally a generic allow-list scan:
# different upstreams use different file names, and silently omitting all of
# them is worse than copying two equivalent copies.
foreach(required IN ITEMS COMPONENT SOURCE_DIR INSTALL_DIR)
  if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
    message(FATAL_ERROR "install-upstream-licenses: missing ${required}")
  endif()
endforeach()

set(destination "${INSTALL_DIR}/share/paleo-source-licenses/${COMPONENT}")
file(MAKE_DIRECTORY "${destination}")
set(copied FALSE)
foreach(name IN ITEMS
    LICENSE LICENSE.txt LICENSE.TXT LICENSE.md LICENSE.MD
    COPYING COPYING.txt COPYING.TXT copying.txt copying.md
    COPYRIGHT copyright Copyright
    NOTICE NOTICE.txt notice.txt)
  if(EXISTS "${SOURCE_DIR}/${name}" AND NOT IS_DIRECTORY "${SOURCE_DIR}/${name}")
    file(COPY "${SOURCE_DIR}/${name}" DESTINATION "${destination}")
    set(copied TRUE)
  endif()
endforeach()
if(EXISTS "${SOURCE_DIR}/debian/copyright" AND NOT IS_DIRECTORY "${SOURCE_DIR}/debian/copyright")
  file(COPY "${SOURCE_DIR}/debian/copyright" DESTINATION "${destination}")
  file(RENAME "${destination}/copyright" "${destination}/debian-copyright")
  set(copied TRUE)
endif()
if(DEFINED PATCH_DIR AND NOT "${PATCH_DIR}" STREQUAL "" AND EXISTS "${PATCH_DIR}")
  file(COPY "${PATCH_DIR}" DESTINATION "${destination}")
  set(copied TRUE)
endif()
if(NOT copied)
  message(FATAL_ERROR "install-upstream-licenses: no license/copyright file found for ${COMPONENT} in ${SOURCE_DIR}")
endif()
