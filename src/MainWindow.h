#pragma once

#include <QMainWindow>
#include <QThreadPool>
#include <optional>

class QLineEdit;
class QListView;
class StatusLine;
class MarkdownView;
class OutlineModel;

class MainWindow : public QMainWindow {
        Q_OBJECT
    public:
        explicit MainWindow(QWidget *parent = nullptr, bool offline = false);
        void openFile(const QString &path, const QString &fragment = {},
                      std::optional<int> line = {});
        void chooseFile();
        bool goToLine(int line);
        bool reloadFile(std::optional<int> line = {});
        bool isLoading() const {
                return loading;
        }

    signals:
        void loadFinished(bool success, bool reload);

    protected:
        void dragEnterEvent(QDragEnterEvent *) override;
        void dropEvent(QDropEvent *) override;
        void resizeEvent(QResizeEvent *) override;

    private:
        void loadFile(const QString &path, const QString &fragment, std::optional<int> line,
                      bool reload);
        void toggleOutline();
        QWidget *createSearchRow();
        void showSearch(bool show);
        void navigate(const QString &fragment);
        void followLink(const QString &href);
        void updateOutline();
        MarkdownView *view;
        QWidget *side, *search;
        QLineEdit *query;
        StatusLine *status;
        QListView *outline;
        OutlineModel *headings;
        const bool offline;
        bool wantOutline = false;
        bool loading = false;
        int generation = 0;
        QThreadPool loader;
};
