#include "Viewer.h"
#include <QApplication>
#include <QScreen>
#include <QTimer>

int main(int argc,char** argv) {
    QApplication app(argc,argv);
    app.setApplicationName("CameraViewer");
    app.setOrganizationName("AutomationLab");
    app.setApplicationVersion("1.0.0");
    viewer::theme();
    app.setWindowIcon(viewer::logo());
    viewer::Viewer window;
    const auto area=app.primaryScreen()->availableGeometry();
    if (area.width()<1190 || area.height()<815) window.showMaximized();
    else {
        window.resize(std::min(1336,area.width()-50),std::min(856,area.height()-68));
        window.show();
    }
    return app.exec();
}
