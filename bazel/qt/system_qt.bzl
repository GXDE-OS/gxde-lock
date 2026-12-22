"""Repository rule that exposes system Qt6 to Bazel
"""

_BUILD = """\
load("@rules_cc//cc:defs.bzl", "cc_library")

package(default_visibility = ["//visibility:public"])

cc_library(
    name = "qt6",
    hdrs = glob(["include/**"], allow_empty = True),
    includes = [
        "include",
        "include/QtCore",
        "include/QtCore/6.8.2",
        "include/QtCore/6.8.2/QtCore",
        "include/QtGui",
        "include/QtGui/6.8.2",
        "include/QtGui/6.8.2/QtGui",
        "include/QtWidgets",
        "include/QtNetwork",
        "include/QtDBus",
        "include/QtXml",
        "include/QtSvg",
        "include/QtWaylandClient",
        "include/QtWaylandClient/6.8.2",
        "include/QtWaylandClient/6.8.2/QtWaylandClient",
        "include/QtWaylandGlobal",
        "include/QtWaylandGlobal/6.8.2",
        "include/QtWaylandGlobal/6.8.2/QtWaylandGlobal",
        "include/QtConcurrent",
        "include/QtQml",
        "include/QtQuick",
        "include/QtMultimedia",
        "mkspecs",
    ],
    linkopts = [
        "-L{libdir}",
        "-lQt6Core",
        "-lQt6Gui",
        "-lQt6Widgets",
        "-lQt6Network",
        "-lQt6DBus",
        "-lQt6Xml",
        "-lQt6Svg",
        "-lQt6Concurrent",
        "-lQt6Qml",
        "-lQt6Quick",
        "-lQt6Multimedia",
    ],
)
"""

def _impl(rctx):
    rctx.symlink(rctx.attr.include_dir, "include")
    rctx.symlink(rctx.attr.mkspecs_dir, "mkspecs")
    rctx.file("WORKSPACE", "")
    rctx.file("BUILD.bazel", _BUILD.format(libdir = rctx.attr.lib_dir))

system_qt_repo = repository_rule(
    implementation = _impl,
    local = True,
    attrs = {
        "include_dir": attr.string(mandatory = True),
        "mkspecs_dir": attr.string(mandatory = True),
        "lib_dir": attr.string(mandatory = True),
    },
)
