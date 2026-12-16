#pragma once

#include <QAbstractButton>
#include <QFrame>

class MacSwitch : public QAbstractButton {
    Q_OBJECT

public:
    explicit MacSwitch(QWidget* parent = nullptr);
    QSize sizeHint() const override { return QSize(34, 19); }

protected:
    void paintEvent(QPaintEvent* event) override;
};

QFrame* makeMacCard(QWidget* parent = nullptr);
QFrame* makeHairline(QWidget* parent = nullptr);
