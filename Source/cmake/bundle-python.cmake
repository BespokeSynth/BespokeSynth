# Much of this exclusion list was lifted from Blender (GPL-2.0-or-later). Thanks!
# MESSAGE_NEVER keeps this from logging every one of the thousands of copied files.
# on mac, the copied framework has its signature stripped and is re-signed below (and again by BespokeSynthSigned
# for distribution builds), so leaving files out does not break code signing.
file(INSTALL
    "${pyBulkInstallFrom}"
    DESTINATION "${pyBulkInstallTo}"
    USE_SOURCE_PERMISSIONS
    MESSAGE_NEVER
    PATTERN "*.a" EXCLUDE
    PATTERN "*.exe" EXCLUDE
    PATTERN "*.orig" EXCLUDE
    PATTERN "*.pyc" EXCLUDE
    PATTERN "*.pyo" EXCLUDE
    PATTERN "*.rej" EXCLUDE
    PATTERN ".DS_Store" EXCLUDE
    PATTERN ".git" EXCLUDE
    PATTERN ".svn" EXCLUDE
    PATTERN "__MACOSX" EXCLUDE
    PATTERN "__pycache__" EXCLUDE
    PATTERN "idlelib" EXCLUDE
    PATTERN "lib-dynload/_tkinter.*" EXCLUDE
    PATTERN "lib2to3" EXCLUDE
    PATTERN "site-packages" EXCLUDE
    PATTERN "test" EXCLUDE
    PATTERN "tkinter" EXCLUDE
    PATTERN "turtle.py" EXCLUDE
    PATTERN "turtledemo" EXCLUDE
    # documentation: the mac framework ships the full html docs (~1000 files, ~56MB), plus man pages
    PATTERN "Resources/English.lproj" EXCLUDE
    PATTERN "share/doc" EXCLUDE
    PATTERN "share/man" EXCLUDE
    # tcl/tk and its extensions are only used by tkinter, which is excluded above.
    # (regexes are lowercase since cmake lowercases paths before matching on case-insensitive platforms)
    REGEX "/lib/(tcl|tk|itcl|tdbc|thread|sqlite)[0-9a-z]*[0-9][^/]*$" EXCLUDE
    REGEX "/lib/lib(tcl|tk)[^/]*$" EXCLUDE
    REGEX "/lib/(tcl|tk|tcloo)config[.]sh$" EXCLUDE
    REGEX "/lib/tk[.](icns|tiff)$" EXCLUDE
    )

set(BESPOKE_PIP_PACKAGES jedi)

# jedi bundles type stubs for hundreds of third party packages (django, tensorflow, etc), which is ~5000 files.
# those packages aren't installed in our python, so the stubs are dead weight. keep the stdlib stubs, which
# autocomplete uses. jedi treats the missing directories as empty.
function(stripJedi)
    file(GLOB jediThirdParty "${pyDirDst}/lib/python*/site-packages/jedi/third_party" "${pyDirDst}/Lib/site-packages/jedi/third_party")
    foreach(dir ${jediThirdParty})
        file(REMOVE_RECURSE "${dir}/typeshed/stubs" "${dir}/django-stubs")
    endforeach()
endfunction()

if(APPLE)
    function(relinkPySigned binary newPySO)
        execute_process(COMMAND ${CMAKE_INSTALL_NAME_TOOL} -change "${pySO}" "${newPySO}" "${binary}" COMMAND_ECHO STDOUT)
        # relinking invalidates the binary's signature, and on apple silicon an invalid signature gets it killed on launch.
        # the --deep signing of the framework below doesn't reach bin/, so re-sign it here (ensurepip/pip run it next)
        execute_process(COMMAND codesign --force -s - "${binary}")
    endfunction()
    file(CREATE_LINK "${pyMajDotMin}" "${pyBulkInstallTo}/Current" SYMBOLIC)  # Make codesign happy
    file(CREATE_LINK "../Frameworks/${pyFWName}/Versions/${pyMajDotMin}" "${bundleContents}/Resources/python" SYMBOLIC)
    file(CREATE_LINK "python${pyMajDotMin}" "${pyDirDst}/bin/python" SYMBOLIC)
    get_filename_component(pySO "${Python_LIBRARIES}" REALPATH)
    get_filename_component(pySOName "${pySO}" NAME)
    string(REGEX REPLACE ".*/${pyFWName}" "${pyFWName}" pyFWRelative "${pySO}")
    set(pyExecutable "${pyDirDst}/bin/python${pyMajDotMin}")
    # python.org Python links and is linked without @rpath, the next 3 lines fix this.
    execute_process(COMMAND ${CMAKE_INSTALL_NAME_TOOL} -change "${pySO}" "@loader_path/../Frameworks/${pyFWRelative}" "${targetBinary}")
    relinkPySigned("${pyExecutable}" "@executable_path/../${pySOName}")
    relinkPySigned("${pyDirDst}/Resources/Python.app/Contents/MacOS/Python" "@executable_path/../../../../${pySOName}")
    execute_process(COMMAND chmod -R u+w "${bundleContents}/Frameworks/${pyFWName}")
    execute_process(COMMAND "${pyExecutable}" -m ensurepip COMMAND_ECHO STDOUT)
    execute_process(COMMAND "${pyExecutable}" -m pip install ${BESPOKE_PIP_PACKAGES} COMMAND_ECHO STDOUT)
    stripJedi()
    # sign after pip, so the files it adds are part of the framework's seal
    execute_process(COMMAND codesign --remove-signature --deep "${bundleContents}/Frameworks/${pyFWName}")
    execute_process(COMMAND codesign -s - --deep "${bundleContents}/Frameworks/${pyFWName}")
elseif(WIN32)
    get_filename_component(pyDirSrc "${Python_EXECUTABLE}" DIRECTORY)
    file(GLOB pyBinaries LIST_DIRECTORIES false "${pyDirSrc}/*.dll" "${pyDirSrc}/*.exe")
    file(INSTALL ${pyBinaries} DESTINATION "${pyDirDst}")
    file(INSTALL "${pyDirSrc}/DLLs" DESTINATION "${pyDirDst}")
    file(INSTALL "${CMAKE_CURRENT_BINARY_DIR}/python.manifest" DESTINATION "${pyDirDst}")
    set(pyExecutable "${pyDirDst}/python.exe")
    execute_process(COMMAND "${pyExecutable}" -m ensurepip)
    execute_process(COMMAND "${pyExecutable}" -m pip install ${BESPOKE_PIP_PACKAGES})
    stripJedi()
else()
    get_filename_component(pySO "${Python_LIBRARIES}" REALPATH)
    file(INSTALL "${pySO}" DESTINATION "${pyDirDst}/bin")
    execute_process(COMMAND ${CMAKE_COMMAND} -E copy "${Python_EXECUTABLE}" "${pyDirDst}/bin/python")
    execute_process(COMMAND patchelf --set-rpath "$ORIGIN" "${pyDirDst}/bin/python")
    set(pyExecutable "${pyDirDst}/bin/python")
endif()


