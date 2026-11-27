#include "UI/MistralWindow.h"
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>
using namespace helios;
namespace {
ProductLayer generatedLayer(const QString &directory) {
  ProductLayer layer;
  layer.id = "generated";
  layer.kind = "optical";
  layer.label = "GENERATED QA harbour preview";
  layer.preview = directory + "/preview.png";
  layer.bounds = {10, 20, 12, 24};
  layer.pixelSize = {320, 240};
  layer.resolution = 10;
  layer.manifestHash = "generated";
  QImage image(320, 240, QImage::Format_RGB32);
  image.fill(QColor(30, 60, 90));
  image.save(layer.preview, "PNG");
  return layer;
}
} // namespace

class MistralUiTests : public QObject {
  Q_OBJECT
private slots:
  void offlineWindowNeverOffersAnUpload() {
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root.path() + "/settings");
    MistralWindow window(root.path() + "/profile", false);
    auto *analyze = window.findChild<QPushButton *>("mistralAnalyze");
    auto *cancel = window.findChild<QPushButton *>("mistralCancel");
    auto *status = window.findChild<QLabel *>("mistralStatus");
    auto *accept = window.findChild<QPushButton *>("mistralAccept");
    auto *analysis = window.findChild<QPlainTextEdit *>("mistralAnalysis");
    auto *proposals = window.findChild<QListWidget *>("mistralProposals");
    auto *model = window.findChild<QComboBox *>("mistralModel");
    auto *target = window.findChild<QLineEdit *>("mistralTarget");
    QVERIFY(analyze && cancel && status && accept && analysis && proposals && model && target);
    QVERIFY(!analyze->isEnabled());
    QVERIFY(!cancel->isEnabled());
    QVERIFY(!accept->isEnabled());
    QVERIFY(status->text().contains("offline"));
    QVERIFY(analysis->isReadOnly());
    QCOMPARE(proposals->count(), 0);
    QVERIFY(model->isEditable());
    QVERIFY(model->findText(mistralDefaultModel()) >= 0);
    QVERIFY(!target->placeholderText().isEmpty());
    QVERIFY(!window.busy());
  }
  void evidenceSelectionAndInvalidation() {
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root.path() + "/settings");
    MistralWindow window(root.path() + "/profile", false);
    auto *analyze = window.findChild<QPushButton *>("mistralAnalyze");
    auto *status = window.findChild<QLabel *>("mistralStatus");
    const auto evidence = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto mission = QUuid::createUuid().toString(QUuid::WithoutBraces);
    window.setEvidence(generatedLayer(root.path()), evidence, mission);
    QVERIFY(!analyze->isEnabled());
    window.invalidateEvidence();
    QVERIFY(!analyze->isEnabled());
    window.resolveProposal("missing", false, "Generated message");
    QVERIFY(status->text().contains("Generated message"));
    QVERIFY(!window.busy());
  }
};
QTEST_MAIN(MistralUiTests)
#include "MistralUiTests.moc"
