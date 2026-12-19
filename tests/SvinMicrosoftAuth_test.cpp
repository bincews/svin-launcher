// SPDX-License-Identifier: GPL-3.0-only
// This fixture has no path to a live HTTP endpoint or a real account store.
#include <QBuffer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QUrlQuery>
#include "minecraft/auth/steps/MSAStep.h"

class FixtureReply final : public QNetworkReply {
public:
    FixtureReply(const QNetworkRequest& req, const QByteArray& response, int status, QObject* parent) : QNetworkReply(parent)
    {
        setUrl(req.url());
        setRequest(req);
        setOperation(QNetworkAccessManager::PostOperation);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        if (status == 400) setError(QNetworkReply::ProtocolInvalidOperationError, QStringLiteral("Fixture HTTP 400"));
        buffer.setData(response);
        buffer.open(QIODevice::ReadOnly);
        open(QIODevice::ReadOnly);
        QTimer::singleShot(0, this, [this] { setFinished(true); emit readyRead(); emit finished(); });
    }
    void abort() override {}
    qint64 bytesAvailable() const override { return buffer.bytesAvailable() + QNetworkReply::bytesAvailable(); }
protected:
    qint64 readData(char* dest, qint64 n) override { return buffer.read(dest, n); }
private:
    QBuffer buffer;
};

class FixtureManager final : public QNetworkAccessManager {
public:
    int requests = 0;
    int status = 200;
    QByteArray response = R"({"token_type":"Bearer","expires_in":3600,"access_token":"unit-access","refresh_token":"unit-rotated"})";
    QUrl url;
    QUrlQuery form;
protected:
    QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice* body) override
    {
        ++requests;
        url = request.url();
        form = QUrlQuery(body ? QString::fromUtf8(body->readAll()) : QString());
        return new FixtureReply(request, response, status, this);
    }
};

class SvinMicrosoftAuthTest : public QObject {
    Q_OBJECT
private slots:
    void staleIdIsNeverRefreshedUnderAnotherApp()
    {
        AccountData data;
        data.msaClientID = "previous-app";
        data.msaToken.refresh_token = "unit-existing";
        FixtureManager network;
        MSAStep step(&data, true, "different-app", &network);
        QSignalSpy end(&step, &AuthStep::finished);
        step.perform();
        QCOMPARE(end.size(), 1);
        QCOMPARE(end.first().first().value<AccountTaskState>(), AccountTaskState::STATE_DISABLED);
        QCOMPARE(network.requests, 0);
        QCOMPARE(data.msaToken.refresh_token, QString("unit-existing"));
        QCOMPARE(data.msaClientID, QString("previous-app"));
    }
    void noApplicationIdDoesNotAskForSignIn()
    {
        AccountData data;
        FixtureManager network;
        MSAStep step(&data, false, {}, &network);
        QSignalSpy end(&step, &AuthStep::finished);
        QSignalSpy browser(&step, &MSAStep::authorizeWithBrowser);
        step.perform();
        QCOMPARE(end.size(), 1);
        QCOMPARE(end.first().first().value<AccountTaskState>(), AccountTaskState::STATE_DISABLED);
        QCOMPARE(browser.size(), 0);
        QCOMPARE(network.requests, 0);
    }
    void browserUsesMicrosoftPkceAndLocalhost()
    {
        AccountData data;
        data.internalId = "unit-internal";
        FixtureManager network;
        MSAStep step(&data, false, "local-test-id", &network);
        QSignalSpy browser(&step, &MSAStep::authorizeWithBrowser);
        step.perform();
        QCOMPARE(browser.size(), 1);
        const QUrl url = browser.first().first().toUrl();
        QCOMPARE(url.host(), QString("login.microsoftonline.com"));
        QCOMPARE(url.scheme(), QString("https"));
        QUrlQuery q(url);
        QCOMPARE(q.queryItemValue("client_id"), QString("local-test-id"));
        QCOMPARE(q.queryItemValue("code_challenge_method"), QString("S256"));
        QVERIFY(!q.queryItemValue("code_challenge").isEmpty());
        QVERIFY(!q.queryItemValue("state").isEmpty());
        QVERIFY(!q.hasQueryItem("client_secret"));
        const QUrl callback(q.queryItemValue("redirect_uri", QUrl::FullyDecoded));
        QVERIFY(callback.host() == "localhost" || callback.host() == "127.0.0.1");
        QCOMPARE(callback.scheme(), QString("http"));
        QVERIFY(callback.port() > 0);
        QCOMPARE(data.internalId, QString("unit-internal"));
        QCOMPARE(network.requests, 0);
    }
    void revokedRefreshNeedsSignInOnlyOnce()
    {
        AccountData data;
        data.msaClientID = "local-test-id";
        data.msaToken.refresh_token = "unit-existing";
        FixtureManager network;
        network.status = 400;
        network.response = R"({"error":"invalid_grant"})";
        MSAStep step(&data, true, "local-test-id", &network);
        QSignalSpy end(&step, &AuthStep::finished);
        step.perform();
        QTRY_COMPARE_WITH_TIMEOUT(end.size(), 1, 2000);
        QCOMPARE(end.first().first().value<AccountTaskState>(), AccountTaskState::STATE_DISABLED);
        QCOMPARE(network.requests, 1);
        QCOMPARE(data.msaToken.refresh_token, QString("unit-existing"));
    }
    void transientRefreshErrorKeepsCachedAccount()
    {
        AccountData data;
        data.msaClientID = "local-test-id";
        data.msaToken.refresh_token = "unit-existing";
        FixtureManager network;
        network.status = 400;
        network.response = R"({"error":"temporarily_unavailable","error_description":"invalid_grant"})";
        MSAStep step(&data, true, "local-test-id", &network);
        QSignalSpy end(&step, &AuthStep::finished);
        step.perform();
        QTRY_COMPARE_WITH_TIMEOUT(end.size(), 1, 2000);
        QVERIFY(end.first().first().value<AccountTaskState>() != AccountTaskState::STATE_DISABLED);
        QCOMPARE(data.msaToken.refresh_token, QString("unit-existing"));
    }

    void refreshRotatesTokenWithoutLaunchingBrowser()
    {
        AccountData data;
        data.msaClientID = "local-test-id";
        data.msaToken.refresh_token = "unit-existing";
        FixtureManager network;
        MSAStep step(&data, true, "local-test-id", &network);
        QSignalSpy end(&step, &AuthStep::finished);
        QSignalSpy browser(&step, &MSAStep::authorizeWithBrowser);
        step.perform();
        QTRY_COMPARE_WITH_TIMEOUT(end.size(), 1, 2000);
        QCOMPARE(end.first().first().value<AccountTaskState>(), AccountTaskState::STATE_WORKING);
        QCOMPARE(browser.size(), 0);
        QCOMPARE(network.requests, 1);
        QCOMPARE(network.url, QUrl("https://login.microsoftonline.com/consumers/oauth2/v2.0/token"));
        QCOMPARE(network.form.queryItemValue("client_id"), QString("local-test-id"));
        QCOMPARE(network.form.queryItemValue("grant_type"), QString("refresh_token"));
        QCOMPARE(network.form.queryItemValue("refresh_token"), QString("unit-existing"));
        QVERIFY(!network.form.hasQueryItem("client_secret"));
        QVERIFY(!network.form.hasQueryItem("redirect_uri"));
        QCOMPARE(data.msaToken.refresh_token, QString("unit-rotated"));
        QCOMPARE(data.msaToken.token, QString("unit-access"));
        QVERIFY(data.msaToken.extra.isEmpty());
    }
};

QTEST_GUILESS_MAIN(SvinMicrosoftAuthTest)
#include "SvinMicrosoftAuth_test.moc"
