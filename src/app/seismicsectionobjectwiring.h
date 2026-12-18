// 层：组装根
#pragma once

class AppContext;
class PaleoMainWindow;
namespace paleo::host {
class IPaleoAppContext;
class IPaleoShellHost;
}

// app/seismicsectionobjectwiring.h — 地震剖面数据对象的组装根：
// 创建 SeismicSectionObjectStore（数据层）与 SeismicSectionObjectController（功能层），
// 跟随工程开合重绑并在主窗挂接停靠面板、地图叠加器、双向联动与命令入口。幂等。
namespace paleo::app {
void installSeismicSectionObjectsOnHost(paleo::host::IPaleoAppContext &app,
                                        paleo::host::IPaleoShellHost &shell);
void installSeismicSectionObjects(AppContext *ctx, PaleoMainWindow *window);
}
