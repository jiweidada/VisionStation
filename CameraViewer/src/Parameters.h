#pragma once
#include "CameraWorker.h"
#include "Theme.h"
#include <QDoubleSpinBox>
#include <QSlider>

namespace viewer {
class Parameters final: public QFrame {
    Q_OBJECT
public:
    Parameters();
    void showSettings(const CameraCapabilities& limits,const CameraParameters& p);
    void clear();
    void allow(bool on);
    bool dirty() const;
signals:
    void refresh();
    void apply(const VscParameters &p);
    void invalid(const QString& message);
private:
    void sync();
    void updateActions();
    CameraParameters requested() const;
    CameraCapabilities caps{};
    CameraParameters actual{};
    bool loading=false,allowed=false;
    QWidget *editor;
    QDoubleSpinBox *exposure,*gain,*fps,*widthBox,*heightBox,*xBox,*yBox;
    QLabel *gainRange,*exposureRange,*sensor;
    QSlider *exposureSlide,*gainSlide;
    Combo *formats;
    QPushButton *revert,*commit,*reload;
};
}
