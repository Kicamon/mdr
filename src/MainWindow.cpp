#include "MainWindow.h"
#include "DesignSystem.h"
#include "MarkdownView.h"
#include "StatusLine.h"

#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QShortcut>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <algorithm>

namespace D = Design;

// One model, not a widget per heading. Only the visible outline rows paint.
class OutlineModel : public QAbstractListModel {
    public:
        using QAbstractListModel::QAbstractListModel;
        QVector<Heading> items;
        void setHeadings(const QVector<Heading> &headings) {
                beginResetModel();
                items = headings;
                endResetModel();
        }
        int rowCount(const QModelIndex &parent = {}) const override {
                return parent.isValid() ? 0 : items.size();
        }
        QVariant data(const QModelIndex &index, int role) const override {
                if (!index.isValid()) {
                        return {};
                }
                const auto &h = items[index.row()];
                if (role == Qt::DisplayRole) {
                        return h.title;
                }
                if (role == Qt::ToolTipRole) {
                        return h.title.toHtmlEscaped();
                }
                if (role == Qt::UserRole) {
                        return h.level;
                }
                return {};
        }
};

namespace
{
class OutlineDelegate : public QStyledItemDelegate {
    public:
        using QStyledItemDelegate::QStyledItemDelegate;
        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override {
                return { 120, 33 };
        }
        void paint(QPainter *p, const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override {
                const bool active = option.state & QStyle::State_Selected;
                const auto rect = option.rect;
                const int level = index.data(Qt::UserRole).toInt();
                p->save();
                if (active || (option.state & QStyle::State_MouseOver)) {
                        p->fillRect(rect, active ? D::Border : D::Stripe);
                }
                if (active) {
                        p->fillRect(QRect(rect.left(), rect.top(), 3, rect.height()), D::Link);
                }
                p->setFont(D::ui(D::OutlineSize, level == 1));
                p->setPen(active ? D::Text : level <= 2 ? D::Muted : D::Dim);
                const auto r = rect.adjusted(18 + (level - 1) * 13, 0, -10, 0);
                p->drawText(r, Qt::AlignVCenter | Qt::AlignLeft,
                            p->fontMetrics().elidedText(index.data().toString(), Qt::ElideRight,
                                                        r.width()));
                p->restore();
        }
};

QString droppedFile(const QMimeData *mime) {
        const auto urls = mime->urls();
        if (urls.size() != 1 || !urls.first().isLocalFile() ||
            !urls.first().authority().isEmpty()) {
                return {};
        }
        const QString path = urls.first().toLocalFile();
        return LinkHandler::isMarkdown(path) ? path : QString{};
}
} // namespace

MainWindow::MainWindow(QWidget *parent, bool offline)
    : QMainWindow(parent)
    , offline(offline) {
        setWindowTitle("markread");
        setAcceptDrops(true);
        loader.setMaxThreadCount(1);
        auto *root = new QWidget;
        setCentralWidget(root);
        auto *column = new QVBoxLayout(root);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(0);
        auto *row = new QHBoxLayout;
        row->setSpacing(0);
        column->addLayout(row, 1);
        side = new QWidget;
        side->setObjectName("side");
        side->setFixedWidth(240);
        auto *sidebar = new QVBoxLayout(side);
        sidebar->setContentsMargins(0, 0, 1, 0);
        auto *caption = new QLabel("目录");
        caption->setContentsMargins(18, 15, 0, 6);
        caption->setObjectName("muted");
        caption->setFont(D::ui(D::OutlineSize, true));
        sidebar->addWidget(caption);
        outline = new QListView;
        headings = new OutlineModel(this);
        outline->setModel(headings);
        outline->setItemDelegate(new OutlineDelegate(outline));
        outline->setFrameShape(QFrame::NoFrame);
        outline->setEditTriggers(QAbstractItemView::NoEditTriggers);
        outline->setUniformItemSizes(true);
        outline->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        outline->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        outline->setMouseTracking(true);
        sidebar->addWidget(outline);
        row->addWidget(side);
        side->hide();
        view = new MarkdownView;
        row->addWidget(view, 1);

        search = createSearchRow();
        column->addWidget(search);
        status = new StatusLine(view);
        column->addWidget(status);
        connect(status, &StatusLine::openRequested, this, &MainWindow::chooseFile);
        connect(view, &MarkdownView::linkActivated, this, &MainWindow::followLink);
        auto jump = [this](const QModelIndex &index) {
                if (!index.isValid()) {
                        return;
                }
                view->scrollToBlock(headings->items.at(index.row()).block);
                view->setFocus();
        };
        connect(outline, &QListView::clicked, this, jump);
        connect(outline, &QListView::activated, this, jump);
        connect(view, &MarkdownView::positionChanged, this, [this](int block) {
                if (!side->isVisible()) {
                        return;
                }
                const auto &items = headings->items;
                auto it = std::upper_bound(items.cbegin(), items.cend(), block,
                                           [](int id, const Heading &h) { return id < h.block; });
                const int row = std::max(0, int(it - items.cbegin()) - 1);
                if (row != outline->currentIndex().row()) {
                        outline->setCurrentIndex(headings->index(row));
                }
        });
        new QShortcut(QKeySequence::Open, this, [this] { chooseFile(); });
        new QShortcut(QKeySequence("Ctrl+B"), this, [this] { toggleOutline(); });
        setMinimumSize(420, 300);
        resize(1140, 820);
        view->setFocus();
}

QWidget *MainWindow::createSearchRow() {
        auto *prompt = new QWidget;
        prompt->setObjectName("searchRow");
        prompt->setFixedHeight(D::StatusHeight);
        auto *row = new QHBoxLayout(prompt);
        row->setContentsMargins(12, 0, 12, 0);
        row->setSpacing(4);
        query = new QLineEdit;
        query->setObjectName("find");
        query->setFont(D::mono(D::StatusSize));
        query->setPlaceholderText("在文档中查找");
        row->addWidget(query, 1);
        auto *matches = new QLabel;
        matches->setObjectName("matches");
        matches->setFont(D::status(true));
        row->addWidget(matches);

        auto button = [row](const QString &text, const QString &tip) {
                auto *item = new QToolButton;
                item->setText(text);
                item->setFont(D::status());
                item->setToolTip(tip);
                item->setAccessibleName(tip);
                item->setCursor(Qt::PointingHandCursor);
                row->addWidget(item);
                return item;
        };
        auto *prev = button(" ↑ ", "上一个  Shift+Enter");
        auto *next = button(" ↓ ", "下一个  Enter");
        auto *close = button(" × ", "关闭查找  Esc");
        connect(query, &QLineEdit::textChanged, view,
                [this](const QString &text) { view->find(text); });
        connect(query, &QLineEdit::returnPressed, this, [this] { view->nextMatch(); });
        connect(prev, &QToolButton::clicked, this, [this] { view->nextMatch(true); });
        connect(next, &QToolButton::clicked, this, [this] { view->nextMatch(); });
        connect(close, &QToolButton::clicked, this, [this] { showSearch(false); });
        connect(view, &MarkdownView::matchesChanged, this, [this, matches](int current, int total) {
                matches->setText(query->text().isEmpty() ?
                                     QString{} :
                                     QString("[%1/%2]").arg(current).arg(total));
        });
        new QShortcut(QKeySequence::Find, this, [this] { showSearch(true); });
        new QShortcut(QKeySequence("Escape"), prompt, [this] { showSearch(false); });
        new QShortcut(QKeySequence("Shift+Return"), prompt, [this] { view->nextMatch(true); });
        new QShortcut(QKeySequence("F3"), prompt, [this] { view->nextMatch(); });
        new QShortcut(QKeySequence("Shift+F3"), prompt, [this] { view->nextMatch(true); });
        prompt->hide();
        return prompt;
}

void MainWindow::showSearch(bool show) {
        search->setVisible(show);
        if (show) {
                query->setFocus();
                query->selectAll();
        } else {
                query->clear();
                view->setFocus();
        }
}

void MainWindow::resizeEvent(QResizeEvent *event) {
        QMainWindow::resizeEvent(event);
        updateOutline();
}

void MainWindow::updateOutline() {
        const bool available = !headings->items.isEmpty() && width() >= 740;
        side->setVisible(wantOutline && available);
}

void MainWindow::toggleOutline() {
        wantOutline = !wantOutline;
        updateOutline();
        view->setFocus();
}

void MainWindow::chooseFile() {
        const QString path = QFileDialog::getOpenFileName(this, "打开 Markdown",
                                                          view->document().path,
                                                          "Markdown (*.md *.markdown *.mdown "
                                                          "*.mkdn *.mkd *.MD *.MARKDOWN)");
        if (!path.isEmpty()) {
                openFile(path);
        }
}

void MainWindow::openFile(const QString &path, const QString &fragment, std::optional<int> line) {
        loadFile(path, fragment, line, false);
}

bool MainWindow::goToLine(int line) {
        if (line < 1 || view->document().path.isEmpty()) {
                return false;
        }
        view->scrollToSourceLine(line);
        return true;
}

bool MainWindow::reloadFile(std::optional<int> line) {
        const QString path = view->document().path;
        if (path.isEmpty()) {
                return false;
        }
        loadFile(path, {}, line, true);
        return true;
}

void MainWindow::loadFile(const QString &path, const QString &fragment, std::optional<int> line,
                          bool reload) {
        const int ticket = ++generation;
        loading = true;
        loader.clear();
        loader.start([this, ticket, path, fragment, line, reload] {
                auto doc = std::make_shared<MarkdownDocument>();
                QString error;
                doc->load(path, error);
                QMetaObject::invokeMethod(
                    this,
                    [this, ticket, doc, fragment, line, reload, error] {
                            if (ticket != generation) {
                                    return;
                            }
                            if (!error.isEmpty()) {
                                    loading = false;
                                    emit loadFinished(false, reload);
                                    if (!reload) {
                                            QMessageBox::warning(this, "无法打开文件", error);
                                    }
                                    return;
                            }
                            setWindowTitle(QFileInfo(doc->path).fileName() + " — markread");
                            headings->setHeadings(doc->model.headings);
                            status->setFilePath(doc->path);
                            if (!reload) {
                                    showSearch(false);
                            }
                            updateOutline();
                            // The status line and outline can change the available viewport.
                            centralWidget()->layout()->activate();
                            doc->offline = offline;
                            view->setDocument(doc, reload && !line);
                            if (reload && !query->text().isEmpty()) {
                                    view->find(query->text(), false);
                            }
                            if (line) {
                                    view->scrollToSourceLine(*line);
                            } else if (!fragment.isEmpty()) {
                                    navigate(fragment);
                            }
                            loading = false;
                            emit loadFinished(true, reload);
                    },
                    Qt::QueuedConnection);
        });
}

void MainWindow::followLink(const QString &href) {
        const auto &doc = view->document();
        const auto target = LinkHandler::resolve(doc.path, href);
        if (!LinkHandler::isMarkdown(target.path)) {
                return;
        }
        if (target.path == doc.path) {
                navigate(target.fragment);
        } else {
                openFile(target.path, target.fragment);
        }
}

void MainWindow::navigate(const QString &fragment) {
        const auto &anchors = view->document().model.anchors;
        view->scrollToBlock(fragment.isEmpty() ? 0 :
                                                 anchors.value(LinkHandler::slug(fragment), -1));
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event) {
        if (!droppedFile(event->mimeData()).isEmpty()) {
                event->acceptProposedAction();
        }
}

void MainWindow::dropEvent(QDropEvent *event) {
        const QString path = droppedFile(event->mimeData());
        if (path.isEmpty()) {
                return;
        }
        event->acceptProposedAction();
        openFile(path);
}
