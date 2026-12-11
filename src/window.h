#pragma once

#include <QMainWindow>
#include <memory>

class HudWindow : public QMainWindow {
public:
    explicit HudWindow(QWidget *parent = nullptr);
    ~HudWindow() override;
    void openModel(const QString &path);
    bool saveProject(const QString &path);

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *receiver, QEvent *event) override;

private:
    struct Ui;
    std::unique_ptr<Ui> ui;
};
