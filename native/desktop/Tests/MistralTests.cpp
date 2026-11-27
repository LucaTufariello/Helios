#include "Core/Mistral.h"
#include "Tests/FakeNetwork.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QImage>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QtTest>
using namespace helios;
namespace {
const QString generatedKey = "GENERATED_QA_NOT_A_REAL_MISTRAL_KEY";
QByteArray hashOf(const QByteArray &bytes) {
  return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}
QByteArray answerWith(const QString &content) {
  return QJsonDocument(
             QJsonObject{{"choices",
                          QJsonArray{QJsonObject{{"index", 0},
                                                 {"message", QJsonObject{{"role", "assistant"},
                                                                         {"content", content}}}}}}})
      .toJson(QJsonDocument::Compact);
}
QImage generatedPreview(QSize size, bool transparent = false) {
  QImage image(size, transparent ? QImage::Format_ARGB32 : QImage::Format_RGB32);
  image.fill(transparent ? QColor(0, 0, 0, 0) : QColor(40, 90, 60));
  return image;
}
MistralContext generatedContext() {
  MistralContext context;
  context.missionID = QUuid::createUuid().toString(QUuid::WithoutBraces);
  context.evidenceID = QUuid::createUuid().toString(QUuid::WithoutBraces);
  context.model = "pixtral-large-latest";
  context.bounds = Bounds{10, 20, 12, 24};
  context.pixels = QSize(100, 100);
  context.sourceSHA256 = QString(64, 'a').toLatin1();
  context.contractSHA256 = QString(64, 'b').toLatin1();
  context.responseSHA256 = QString(64, 'c').toLatin1();
  return context;
}
} // namespace

class MistralTests : public QObject {
  Q_OBJECT
private slots:
  void keyModelAndTargetContract() {
    QVERIFY(validMistralKey(generatedKey));
    QVERIFY(!validMistralKey(""));
    QVERIFY(!validMistralKey("short"));
    QVERIFY(!validMistralKey(QString(257, 'a')));
    QVERIFY(!validMistralKey("header\r\ninjection"));
    QVERIFY(!validMistralKey("space separated value"));
    QCOMPARE(mistralCredentialAccount(), QString("mistral"));
    QVERIFY(!mistralModels().isEmpty());
    QVERIFY(mistralModels().contains(mistralDefaultModel()));
    QVERIFY(validMistralModel(mistralDefaultModel()));
    QVERIFY(validMistralModel("pixtral-12b-2409"));
    QVERIFY(!validMistralModel("../escape"));
    QVERIFY(!validMistralModel("model name"));
    QVERIFY(!validMistralModel(""));
    QCOMPARE(mistralTarget("  ships,   radars  "), QString("ships, radars"));
    QCOMPARE(mistralTarget(QString(400, 'x')).size(), 120);
  }
  void previewEncodingStaysABoundedUpload() {
    QSize pixels;
    QString error;
    const auto native = mistralJPEG(generatedPreview({800, 600}), &pixels, &error);
    QVERIFY(error.isEmpty());
    QVERIFY(!native.isEmpty());
    QCOMPARE(pixels, QSize(800, 600));
    QVERIFY(native.size() <= 4 * 1024 * 1024);
    const auto downscaled = mistralJPEG(generatedPreview({3000, 1000}), &pixels, &error);
    QVERIFY(error.isEmpty());
    QVERIFY(!downscaled.isEmpty());
    QCOMPARE(pixels.width(), 1568);
    QVERIFY(pixels.height() < 600);
    QVERIFY(mistralJPEG(generatedPreview({640, 480}, true), &pixels, &error).isEmpty());
    QVERIFY(error.contains("transparent"));
    QVERIFY(mistralJPEG(generatedPreview({4200, 10}), &pixels, &error).isEmpty());
    QVERIFY(!error.isEmpty());
    QVERIFY(mistralJPEG(QImage{}, &pixels, &error).isEmpty());
    QVERIFY(!error.isEmpty());
  }
  void requestBodyCarriesPromptAndImage() {
    QSize pixels;
    QString error;
    const auto jpeg = mistralJPEG(generatedPreview({640, 480}), &pixels, &error);
    QVERIFY(error.isEmpty());
    const auto body =
        mistralRequestBody(mistralDefaultModel(), "Look for ships and cranes", jpeg, pixels);
    QVERIFY(!body.isEmpty());
    QCOMPARE(body["model"].toString(), mistralDefaultModel());
    QVERIFY(std::isfinite(body["temperature"].toDouble()));
    const auto content = body["messages"].toArray().first().toObject()["content"].toArray();
    QCOMPARE(content.size(), 2);
    QCOMPARE(content[0].toObject()["type"].toString(), QString("text"));
    QVERIFY(content[0].toObject()["text"].toString().contains("ships and cranes"));
    QCOMPARE(content[1].toObject()["type"].toString(), QString("image_url"));
    QVERIFY(content[1].toObject()["image_url"].toString().startsWith("data:image/jpeg;base64,"));
    QVERIFY(mistralRequestBody("", "target", jpeg, pixels).isEmpty());
    QVERIFY(mistralRequestBody("../escape", "target", jpeg, pixels).isEmpty());
    QVERIFY(mistralRequestBody(mistralDefaultModel(), "  ", jpeg, pixels).isEmpty());
    QVERIFY(mistralRequestBody(mistralDefaultModel(), "target", {}, pixels).isEmpty());
  }
  void answerParsingKeepsProseAndBoxes() {
    QString error;
    const auto prose = mistralAnswer(answerWith("The harbour is partly cloud covered."), &error);
    QVERIFY(error.isEmpty());
    QVERIFY(!prose.structured);
    QVERIFY(prose.objects.isEmpty());
    QVERIFY(prose.text.contains("cloud covered"));
    const auto contract =
        "```json\n{\"summary\": \"Generated\", \"objects\": ["
        "{\"label\": \"ship\", \"box\": [0.1, 0.2, 0.3, 0.4], \"confidence\": 0.7},"
        "{\"label\": \"crane\", \"box\": [0.5, 0.5, 0.9, 0.9], \"note\": \"generated\"}]}\n```";
    const auto structured = mistralAnswer(answerWith(contract), &error);
    QVERIFY(error.isEmpty());
    QVERIFY(structured.structured);
    QCOMPARE(structured.objects.size(), 2);
    QCOMPARE(structured.objects.first().toObject()["label"].toString(), QString("ship"));
    QCOMPARE(structured.objects.first().toObject()["confidence"].toDouble(), .7);
    QCOMPARE(structured.objects.last().toObject()["note"].toString(), QString("generated"));
    const auto alias = mistralAnswer(
        answerWith("{\"detections\": [{\"label\": \"radar\", \"box\": [0, 0, 1, 1]}]}"), &error);
    QVERIFY(alias.structured);
    QCOMPARE(alias.objects.size(), 1);
    const auto repaired = mistralAnswer(
        answerWith("{\"objects\": [{\"label\": \"antenna\", \"box\": [0.9, 0.9, 0.1, 0.1]},"
                   "{\"label\": \"trench\", \"box\": [0.2, 0.2, 0.6, 0.6]}]}"),
        &error);
    QVERIFY(repaired.structured);
    QCOMPARE(repaired.objects.size(), 1);
    QCOMPARE(repaired.objects.first().toObject()["label"].toString(), QString("trench"));
    const auto parts =
        QJsonDocument(
            QJsonObject{
                {"choices",
                 QJsonArray{QJsonObject{
                     {"message", QJsonObject{{"content", QJsonArray{QJsonObject{
                                                             {"type", "text"},
                                                             {"text", "Generated part"}}}}}}}}}})
            .toJson(QJsonDocument::Compact);
    const auto joined = mistralAnswer(parts, &error);
    QVERIFY(error.isEmpty());
    QCOMPARE(joined.text, QString("Generated part"));
    QVERIFY(!mistralAnswer("{}", &error).text.size());
    QVERIFY(!error.isEmpty());
    error.clear();
    QVERIFY(!mistralAnswer("not json", &error).text.size());
    QVERIFY(!error.isEmpty());
  }
  void proposalsCarryBoundedProvenance() {
    QString error;
    const auto answer = mistralAnswer(
        answerWith("{\"objects\": [{\"label\": \"ship\", \"box\": [0.25, 0.25, 0.75, 0.75], "
                   "\"confidence\": 0.6}]}"),
        &error);
    QVERIFY(error.isEmpty());
    const auto context = generatedContext();
    const auto proposals = mistralProposals(answer, context, &error);
    QVERIFY(error.isEmpty());
    QCOMPARE(proposals.size(), 1);
    const auto proposal = proposals.first().toObject();
    QCOMPARE(proposal["title"].toString(), QString("ship"));
    QCOMPARE(proposal["category"].toString(), QString("ship"));
    QCOMPARE(proposal["state"].toString(), QString("Unreviewed"));
    QCOMPARE(proposal["modelBackend"].toString(), QString("mistral-vision"));
    QCOMPARE(proposal["modelName"].toString(), QString("pixtral-large-latest"));
    QCOMPARE(proposal["evidenceID"].toString(), context.evidenceID);
    QCOMPARE(proposal["inputSHA256"].toString(), QString::fromLatin1(context.sourceSHA256));
    QCOMPARE(proposal["modelContractSHA256"].toString(),
             QString::fromLatin1(context.contractSHA256));
    QCOMPARE(proposal["responseSHA256"].toString(), QString::fromLatin1(context.responseSHA256));
    QCOMPARE(proposal["modelScore"].toDouble(), .6);
    const auto bounds = Bounds::read(proposal["bounds"]);
    QVERIFY(bounds);
    QCOMPARE(bounds->west, 10.5);
    QCOMPARE(bounds->east, 11.5);
    QCOMPARE(bounds->south, 21.0);
    QCOMPARE(bounds->north, 23.0);
    QCOMPARE(proposal["imagePixelBox"].toArray(), QJsonArray({25, 25, 75, 75}));
    QVERIFY(!QUuid(proposal["id"].toString()).isNull());
    // A detection the model did not score is still usable: no calibrated number.
    const auto unscored = mistralAnswer(
        answerWith("{\"objects\": [{\"label\": \"radar\", \"box\": [0.1, 0.1, 0.2, 0.2]}]}"),
        &error);
    const auto withoutScore = mistralProposals(unscored, context, &error);
    QCOMPARE(withoutScore.size(), 1);
    QVERIFY(!withoutScore.first().toObject().contains("modelScore"));
    auto invalid = context;
    invalid.sourceSHA256 = QString(64, 'A').toLatin1();
    QVERIFY(mistralProposals(answer, invalid, &error).isEmpty());
    QVERIFY(!error.isEmpty());
    invalid = context;
    invalid.missionID = "not-a-uuid";
    QVERIFY(mistralProposals(answer, invalid, &error).isEmpty());
    invalid = context;
    invalid.bounds = Bounds{};
    QVERIFY(mistralProposals(answer, invalid, &error).isEmpty());
    invalid = context;
    invalid.pixels = {};
    QVERIFY(mistralProposals(answer, invalid, &error).isEmpty());
  }
  void clientSendsKeyOnlyAsABoundedHeader() {
    qa::FakeNetwork network;
    network.responses.enqueue({answerWith("Generated answer"), 200});
    MistralClient client(nullptr, &network);
    QSignalSpy done(&client, &MistralClient::completed);
    QVERIFY(!client.busy());
    client.start("short", QJsonObject{{"model", "pixtral-large-latest"}});
    QCOMPARE(done.size(), 1);
    QVERIFY(!done.first()[1].toString().isEmpty());
    QCOMPARE(network.requests.size(), 0);
    done.clear();
    QSize pixels;
    QString error;
    const auto body =
        mistralRequestBody(mistralDefaultModel(), "Look for ships",
                           mistralJPEG(generatedPreview({320, 240}), &pixels, &error), pixels);
    QVERIFY(!body.isEmpty());
    client.start(generatedKey, body);
    QTRY_COMPARE(done.size(), 1);
    QVERIFY(done.first()[1].toString().isEmpty());
    QVERIFY(done.first()[0].toByteArray().contains("Generated answer"));
    QCOMPARE(network.requests.size(), 1);
    const auto request = network.requests.first();
    QCOMPARE(request.url().toString(), QString("https://api.mistral.ai/v1/chat/completions"));
    QCOMPARE(request.rawHeader("Authorization"), QByteArray("Bearer ") + generatedKey.toUtf8());
    QCOMPARE(request.rawHeader("Content-Type").left(16), QByteArray("application/json"));
    QVERIFY(network.bodies.first().contains("Look for ships"));
    QVERIFY(!client.busy());
  }
  void clientMapsProviderFailuresWithoutLeakingTheKey() {
    qa::FakeNetwork network;
    QSize pixels;
    QString error;
    const auto body =
        mistralRequestBody(mistralDefaultModel(), "Look for radars",
                           mistralJPEG(generatedPreview({320, 240}), &pixels, &error), pixels);
    QVERIFY(!body.isEmpty());
    MistralClient client(nullptr, &network);
    QSignalSpy done(&client, &MistralClient::completed);
    network.responses.enqueue({{}, 401});
    client.start(generatedKey, body);
    QTRY_COMPARE(done.size(), 1);
    QVERIFY(done.first()[1].toString().contains("rejected"));
    QVERIFY(!done.first()[1].toString().contains(generatedKey));
    QVERIFY(done.first()[0].toByteArray().isEmpty());
    done.clear();
    network.responses.enqueue({{}, 302, 0, QUrl("https://untrusted.example/redirect")});
    client.start(generatedKey, body);
    QTRY_COMPARE(done.size(), 1);
    QVERIFY(done.first()[1].toString().contains("redirect"));
    done.clear();
    network.responses.enqueue({{}, 200, 4 * 1024 * 1024});
    client.start(generatedKey, body);
    QTRY_COMPARE(done.size(), 1);
    QVERIFY(done.first()[1].toString().contains("byte limit"));
    done.clear();
    network.responses.enqueue(
        {QJsonDocument(QJsonObject{{"message", "invalid model"}}).toJson(), 422});
    client.start(generatedKey, body);
    QTRY_COMPARE(done.size(), 1);
    QVERIFY(done.first()[1].toString().contains("invalid model"));
    done.clear();
    client.start(generatedKey, body);
    client.cancel();
    QVERIFY(!client.busy());
    QCOMPARE(done.size(), 0);
  }
};
QTEST_GUILESS_MAIN(MistralTests)
#include "MistralTests.moc"
