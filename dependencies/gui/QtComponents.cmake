# 发布产品前缀和填充测试前缀必须使用同一组件边界。Unix 库另带 lib 前缀和版本化 SONAME。
function(MapWeaverIsQtTestComponent path result)
    if(path MATCHES "(^|/)(QtTest|Qt6Test[^/]*)(/|[.]|$)" OR path MATCHES "(^|/)(libQt6Test[.][^/]+|Test[.]json|qt_lib_testlib[^/]*[.]pri|qt6test[^/]*[.]json)$")
        set(${result} TRUE PARENT_SCOPE)
    else()
        set(${result} FALSE PARENT_SCOPE)
    endif()
endfunction()

# 将 XCB 平台插件注册在安装树的 Qt 插件目录；不影响构建机的平台插件搜索路径。
function(MapWeaverInstallXcbRuntime prefix)
    install(FILES "${prefix}/plugins/platforms/libqxcb.so" DESTINATION plugins/platforms COMPONENT Application)
    # 平台插件动态依赖 Qt 自己的 XcbQpa，不属于应由系统提供的 X11/XCB 库。
    # 同时安装 SONAME 和实际版本文件，保留链接的准备前缀和普通文件布局均可搬移。
    install(FILES "${prefix}/lib/libQt6XcbQpa.so.6" "${prefix}/lib/libQt6XcbQpa.so.${Qt6_VERSION}" DESTINATION lib COMPONENT Application)
endfunction()
