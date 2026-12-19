// SPDX-License-Identifier: GPL-3.0-only
#include <QTemporaryDir>
#include <QBuffer>
#include <QImage>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include "LaunchController.h"
#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/AuthSession.h"
#include "minecraft/auth/MinecraftAccount.h"
#include "minecraft/auth/Parsers.h"

class SkinReply : public QNetworkReply {
   public:
    SkinReply(const QNetworkRequest& request, const QByteArray& png, QObject* parent) : QNetworkReply(parent)
    {
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
        m_png.setData(png);
        m_png.open(QIODevice::ReadOnly);
        open(QIODevice::ReadOnly);
        QTimer::singleShot(0, this, [this] {
            setFinished(true);
            emit readyRead();
            emit finished();
        });
    }

    void abort() override {}
    qint64 bytesAvailable() const override { return m_png.bytesAvailable() + QNetworkReply::bytesAvailable(); }

   protected:
    qint64 readData(char* data, qint64 size) override { return m_png.read(data, size); }

   private:
    QBuffer m_png;
};

class SkinNetwork : public QNetworkAccessManager {
   public:
    QByteArray png;
    QList<QNetworkRequest> requests;

   protected:
    QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override
    {
        requests.append(request);
        const auto body = request.url().host() == "skinsystem.ely.by"
                              ? QByteArray(R"({"SKIN":{"url":"http://ely.by/storage/skins/new.png"}})")
                              : png;
        return new SkinReply(request, body, this);
    }
};

class OfflineAccountTest : public QObject {
    Q_OBJECT
   private slots:
    // Exercise the same AccountList selection and persistence API used by the account menu.
    // These are temporary metadata fixtures, never credentials, login requests, or game sessions.
    void mixedAccountsKeepSelectionAndTexturesAcrossRestart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("accounts.json");
        const auto local = MinecraftAccount::createOffline("MixedProfile");
        const auto msa = MinecraftAccount::createBlankMSA();
        auto* data = msa->accountData();
        data->minecraftProfile.id = "de001ace0519486789abcdef00000001";
        data->minecraftProfile.name = local->profileName();  // same display name, different accounts
        data->minecraftProfile.skin.id = "synthetic-ms-skin";
        data->minecraftProfile.skin.url = "https://textures.minecraft.net/texture/synthetic-skin";
        const Cape cape{ "synthetic-cape", "https://textures.minecraft.net/texture/synthetic-cape", "TEST", {} };
        data->minecraftProfile.capes.insert(cape.id, cape);
        data->minecraftProfile.currentCape = cape.id;
        data->minecraftEntitlement.validity = Validity::Certain;  // explicit no-license fixture
        QVERIFY(!msa->ownsMinecraft());
        QImage image(64, 64, QImage::Format_ARGB32);
        image.fill(Qt::blue);
        QByteArray png;
        QBuffer buffer(&png);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&buffer, "PNG"));
        QVERIFY(local->setOfflineSkin(png));

        {
            AccountList list;
            list.setListFilePath(path);
            list.addAccount(local);
            list.addAccount(msa);
            QCOMPARE(list.count(), 2);
            list.setDefaultAccount(local);
            list.setDefaultAccount(msa);
            QCOMPARE(list.defaultAccount()->profileId(), msa->profileId());
            QVERIFY(list.saveList());
        }
        {
            AccountList list;
            list.setListFilePath(path);
            QVERIFY(list.loadList());
            QCOMPARE(list.count(), 2);
            auto chosen = list.defaultAccount();
            QVERIFY(chosen);
            QCOMPARE(chosen->accountType(), AccountType::MSA);
            QVERIFY(!chosen->ownsMinecraft());
            QVERIFY(chosen->accessToken().isEmpty());
            const auto official = chosen->accountData()->minecraftProfile;
            QCOMPARE(official.skin.url, data->minecraftProfile.skin.url);
            QCOMPARE(official.currentCape, cape.id);
            QCOMPARE(official.capes.value(cape.id).url, cape.url);
            QVERIFY(!chosen->hasOfflineSkin());
            QVERIFY(!chosen->setOfflineSkin(png));

            SkinNetwork fake;
            fake.png = png;
            list.startElySkinRefresh(&fake, "local fixture");
            QTRY_COMPARE(fake.requests.size(), 2);
            QCOMPARE(fake.requests.first().url(), QUrl("https://skinsystem.ely.by/textures/MixedProfile"));
            QCOMPARE(chosen->accountData()->minecraftProfile.skin.url, official.skin.url);

            auto localIndex = list.findAccountByProfileId(local->profileId());
            QVERIFY(localIndex >= 0);
            list.setDefaultAccount(list.at(localIndex));
            QVERIFY(list.saveList());
        }
        AccountList list;
        list.setListFilePath(path);
        QVERIFY(list.loadList());
        QCOMPARE(list.count(), 2);
        auto chosen = list.defaultAccount();
        QVERIFY(chosen);
        QCOMPARE(chosen->accountType(), AccountType::Offline);
        QCOMPARE(chosen->profileId(), local->profileId());
        QVERIFY(chosen->hasOfflineSkin());
        QCOMPARE(chosen->accountData()->minecraftProfile.skin.data, png);
    }

    void officialSessionBoundary()
    {
        const auto msa = MinecraftAccount::createBlankMSA();
        auto session = std::make_shared<AuthSession>();
        session->launchMode = LaunchMode::Normal;
        msa->fillSession(session);
        QVERIFY(!session->isLocalProfile());
        QVERIFY(session->uuid.isEmpty());  // never derive an official UUID from the name

        // Data stays only in this object. No credential, network, or Minecraft process is used.
        auto* data = msa->accountData();
        data->accountState = AccountState::Online;
        data->minecraftProfile.id = "de001ace0519486789abcdef00000002";
        data->minecraftProfile.name = "FixturePlayer";
        data->msaClientID = "fixture-client-only";
        data->mojangservicesToken.extra["xid"] = "fixture-xid";
        data->yggdrasilToken.token = "not-a-network-credential";
        data->minecraftEntitlement.validity = Validity::None;
        QVERIFY(!msa->hasMinecraftEntitlement());
        data->minecraftEntitlement.validity = Validity::Certain;
        QVERIFY(!msa->hasMinecraftEntitlement());
        data->minecraftEntitlement.canPlayMinecraft = true;
        QVERIFY(msa->hasMinecraftEntitlement());  // official subscription
        data->minecraftEntitlement.canPlayMinecraft = false;
        data->minecraftEntitlement.ownsMinecraft = true;
        QVERIFY(msa->hasMinecraftEntitlement());
        LaunchController controller;
        controller.setAccountToUse(msa);
        controller.setLaunchMode(LaunchMode::Normal);
        QCOMPARE(controller.decideLaunchMode(), LaunchDecision::Continue);
        QCOMPARE(controller.m_actualLaunchMode, LaunchMode::Normal);
        session = controller.createSession();
        QVERIFY(!session->isLocalProfile());
        QCOMPARE(session->player_name, data->minecraftProfile.name);
        QCOMPARE(session->uuid, data->minecraftProfile.id);
        QCOMPARE(session->access_token, data->yggdrasilToken.token);
        QCOMPARE(session->microsoftClientId, data->msaClientID);
        QCOMPARE(session->xboxUserId, QString("fixture-xid"));

        session->launchMode = LaunchMode::Offline;
        QVERIFY(session->MakeOffline("FixturePlayer"));
        QVERIFY(!session->isLocalProfile());  // offline MSA is not an Ely.by profile
        QVERIFY(session->microsoftClientId.isEmpty());
        QVERIFY(session->xboxUserId.isEmpty());
        QVERIFY(session->access_token != data->yggdrasilToken.token);
        const auto local = MinecraftAccount::createOffline("OtherFixture");
        QVERIFY(!local->hasMinecraftEntitlement());
        msa->fillSession(session);
        local->fillSession(session);
        QVERIFY(session->isLocalProfile());
        QVERIFY(session->microsoftClientId.isEmpty());
        QVERIFY(session->xboxUserId.isEmpty());
        auto demo = std::make_shared<AuthSession>();
        demo->MakeDemo("Demo", QString());
        QVERIFY(!demo->isLocalProfile());
    }

    void freshOfficialCosmeticsReplaceRemovedSkinAndCape();

    void launchMode_data()
    {
        QTest::addColumn<bool>("offlineProfile");
        QTest::addColumn<bool>("microsoftProfile");
        QTest::addColumn<LaunchMode>("requested");
        QTest::addColumn<LaunchMode>("expected");
        QTest::newRow("offline-normal") << true << false << LaunchMode::Normal << LaunchMode::Offline;
        QTest::newRow("offline-explicit") << true << false << LaunchMode::Offline << LaunchMode::Offline;
        QTest::newRow("offline-demo") << true << false << LaunchMode::Demo << LaunchMode::Demo;
        QTest::newRow("no-account") << false << false << LaunchMode::Normal << LaunchMode::Demo;
        QTest::newRow("microsoft-no-entitlement") << false << true << LaunchMode::Normal << LaunchMode::Demo;
    }

    void launchMode()
    {
        QFETCH(bool, offlineProfile);
        QFETCH(bool, microsoftProfile);
        QFETCH(LaunchMode, requested);
        QFETCH(LaunchMode, expected);
        LaunchController controller;
        if (offlineProfile)
            controller.setAccountToUse(MinecraftAccount::createOffline("LocalPlayer"));
        else if (microsoftProfile) {
            // No network in this unit test: the entitlement response is already known.
            const auto checked = MinecraftAccount::createBlankMSA();
            checked->accountData()->accountState = AccountState::Online;
            checked->accountData()->minecraftEntitlement.validity = Validity::Certain;
            controller.setAccountToUse(checked);
        }
        controller.setLaunchMode(requested);
        QCOMPARE(controller.decideLaunchMode(), LaunchDecision::Continue);
        QCOMPARE(controller.m_actualLaunchMode, expected);
    }

    void localProfileDownloads_data()
    {
        QTest::addColumn<LaunchMode>("requested");
        QTest::addColumn<bool>("downloadsAllowed");
        QTest::newRow("ordinary-launch-downloads-libraries") << LaunchMode::Normal << true;
        QTest::newRow("explicit-offline-uses-cache-only") << LaunchMode::Offline << false;
    }

    void localProfileDownloads()
    {
        QFETCH(LaunchMode, requested);
        QFETCH(bool, downloadsAllowed);
        LaunchController controller;
        controller.setAccountToUse(MinecraftAccount::createOffline("LocalPlayer"));
        controller.setLaunchMode(requested);
        QCOMPARE(controller.decideLaunchMode(), LaunchDecision::Continue);
        const auto session = controller.createSession();
        QCOMPARE(session->launchMode, LaunchMode::Offline);
        QCOMPARE(session->canDownloadGameFiles(), downloadsAllowed);
        QCOMPARE(session->access_token, QString("0"));
        QCOMPARE(session->player_name, QString("LocalPlayer"));
    }

    void existingDownloadPolicyIsUnchanged()
    {
        AuthSession session;
        session.launchMode = LaunchMode::Normal;
        QVERIFY(session.canDownloadGameFiles());
        session.launchMode = LaunchMode::Demo;
        QVERIFY(session.canDownloadGameFiles());
        session.launchMode = LaunchMode::Offline;
        QVERIFY(!session.canDownloadGameFiles());
    }

    void localProfileNeedsNoMicrosoftAccount()
    {
        AccountList accounts;
        QVERIFY(!accounts.anyAccountIsValid());
        auto offline = MinecraftAccount::createOffline("LocalPlayer");
        accounts.addAccount(offline);
        QVERIFY(accounts.anyAccountIsValid());
        QVERIFY(!offline->ownsMinecraft());
        accounts.removeAccount(accounts.index(0));
        QVERIFY(!accounts.anyAccountIsValid());
    }

    void microsoftEntitlementsAreUnchanged()
    {
        AccountList accounts;
        auto account = MinecraftAccount::createBlankMSA();
        accounts.addAccount(account);
        QVERIFY(!accounts.anyAccountIsValid());
        account->accountData()->minecraftEntitlement.ownsMinecraft = true;
        QVERIFY(!accounts.anyAccountIsValid());  // An unverified fixture flag is not an entitlement.
        account->accountData()->minecraftEntitlement.validity = Validity::Certain;
        QVERIFY(accounts.anyAccountIsValid());
    }

    void localProfileSurvivesRestart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("accounts.json");
        const auto offline = MinecraftAccount::createOffline("LocalPlayer");
        {
            AccountList accounts;
            accounts.setListFilePath(path);
            accounts.addAccount(offline);
            accounts.setDefaultAccount(offline);
            QVERIFY(accounts.saveList());
        }
        AccountList restored;
        restored.setListFilePath(path);
        QVERIFY(restored.loadList());
        QCOMPARE(restored.count(), 1);
        QVERIFY(restored.anyAccountIsValid());
        QVERIFY(restored.defaultAccount());
        QCOMPARE(restored.defaultAccount()->accountType(), AccountType::Offline);
        auto session = std::make_shared<AuthSession>();
        session->launchMode = LaunchMode::Offline;
        restored.defaultAccount()->fillSession(session);
        QCOMPARE(session->player_name, QString("LocalPlayer"));
        QCOMPARE(session->uuid, offline->profileId());
        QCOMPARE(session->access_token, QString("0"));
        QCOMPARE(session->launchMode, LaunchMode::Offline);
    }

    void offlineSkinSurvivesRestart()
    {
        const auto offline = MinecraftAccount::createOffline("LocalPlayer");
        QImage image(64, 64, QImage::Format_ARGB32);
        image.fill(Qt::blue);
        QByteArray png;
        QBuffer buffer(&png);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&buffer, "PNG"));
        QSignalSpy changed(offline.get(), &MinecraftAccount::changed);
        QVERIFY(!offline->hasOfflineSkin());
        QVERIFY(offline->setOfflineSkin(png));
        QVERIFY(offline->hasOfflineSkin());
        QVERIFY(offline->setOfflineSkin(png));
        QCOMPARE(changed.size(), 1);
        QVERIFY(!offline->setOfflineSkin("broken skin"));
        QVERIFY(!MinecraftAccount::createBlankMSA()->setOfflineSkin(png));

        const auto restored = MinecraftAccount::loadFromJsonV3(offline->saveToJson());
        QVERIFY(restored);
        QVERIFY(restored->hasOfflineSkin());
        QCOMPARE(restored->accountData()->minecraftProfile.skin.data, png);
        QCOMPARE(restored->profileId(), offline->profileId());
    }

    void refreshesCachedElyAvatarAtStartup()
    {
        QImage image(64, 64, QImage::Format_ARGB32);
        image.fill(Qt::blue);
        QByteArray previousPng;
        QBuffer previous(&previousPng);
        QVERIFY(previous.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&previous, "PNG"));
        auto offline = MinecraftAccount::createOffline("LocalPlayer");
        QVERIFY(offline->setOfflineSkin(previousPng));

        SkinNetwork network;
        image.fill(Qt::green);
        QBuffer updated(&network.png);
        QVERIFY(updated.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&updated, "PNG"));

        AccountList accounts;
        accounts.addAccount(offline);
        accounts.addAccount(MinecraftAccount::createOffline("NoElyAvatar"));
        QSignalSpy changed(&accounts, &AccountList::dataChanged);
        accounts.startElySkinRefresh(&network, "Svin test");
        QTRY_COMPARE(offline->accountData()->minecraftProfile.skin.data, network.png);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(network.requests.size(), 2);
        QCOMPARE(network.requests.first().url(), QUrl("https://skinsystem.ely.by/textures/LocalPlayer"));
        QCOMPARE(network.requests.first().rawHeader("Cache-Control"), QByteArray("no-cache"));
        QCOMPARE(network.requests.last().url(), QUrl("https://ely.by/storage/skins/new.png"));
    }
};

#ifndef Q_MOC_RUN
void OfflineAccountTest::freshOfficialCosmeticsReplaceRemovedSkinAndCape()
    {
        const auto first = QByteArray(R"({"id":"fixture-profile","name":"Fixture","skins":[{"id":"inactive","state":"INACTIVE","url":"https://textures.minecraft.net/texture/old","variant":"SLIM"},{"id":"active","state":"ACTIVE","url":"http://textures.minecraft.net/texture/new","variant":"CLASSIC"}],"capes":[{"id":"active-cape","state":"ACTIVE","url":"http://textures.minecraft.net/texture/cape","alias":"Fixture Cape"}]})");
        const auto reset = QByteArray(R"({"id":"fixture-profile","name":"Fixture","skins":[],"capes":[]})");
        MinecraftProfile current;
        QVERIFY(Parsers::parseMinecraftProfile(first, current));
        QCOMPARE(current.skin.id, QString("active"));
        QCOMPARE(current.skin.url, QString("https://textures.minecraft.net/texture/new"));
        QCOMPARE(current.currentCape, QString("active-cape"));
        QCOMPARE(current.capes.value(current.currentCape).url, QString("https://textures.minecraft.net/texture/cape"));
        QVERIFY(!Parsers::parseMinecraftProfile(QByteArray(R"({"id":"different"})"), current));
        QCOMPARE(current.id, QString("fixture-profile"));  // partial response must not mutate the cache
        QCOMPARE(current.skin.id, QString("active"));
        QVERIFY(Parsers::parseMinecraftProfile(reset, current));
        QCOMPARE(current.name, QString("Fixture"));
        QVERIFY(current.skin.id.isEmpty());
        QVERIFY(current.skin.url.isEmpty());
        QVERIFY(current.currentCape.isEmpty());
        QVERIFY(current.capes.isEmpty());
    }


#endif

QTEST_GUILESS_MAIN(OfflineAccountTest)
#include "OfflineAccount_test.moc"
