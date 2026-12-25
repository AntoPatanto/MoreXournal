# Run by CPack on the staged files of each package. Xournal++'s .deb owns the icons of the .xopp and .xopt files under the
# same paths, so ours must not contain them or dpkg refuses to install both. The other packages keep them.
if (CPACK_GENERATOR STREQUAL "DEB")
    file(GLOB_RECURSE shared_icons "${CPACK_TEMPORARY_DIRECTORY}/*.svg")
    list(FILTER shared_icons INCLUDE REGEX "/icons/hicolor/scalable/mimetypes/[^/]+$")
    if (shared_icons)
        file(REMOVE ${shared_icons})
    endif ()
endif ()
