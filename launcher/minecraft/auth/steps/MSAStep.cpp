// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "MSAStep.h"

#include <QAbstractOAuth2>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QOAuthHttpServerReplyHandler>
#include <QOAuthOobReplyHandler>

#include "Application.h"

#include <QHostAddress>

namespace {

class RefreshReplyHandler final : public QOAuthOobReplyHandler {
public:
    RefreshReplyHandler(bool& grantRevoked, QObject* parent) : QOAuthOobReplyHandler(parent), m_grantRevoked(grantRevoked) {}

protected:
    void networkReplyFinished(QNetworkReply* reply) override
    {
        // Qt 6.11.2 discards OAuth error bodies on non-2xx responses. Look only
        // for the structured invalid_grant code, never use or log the payload.
        constexpr qint64 maxErrorBytes = 16 * 1024;
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 400 &&
            reply->bytesAvailable() <= maxErrorBytes) {
            const auto response = QJsonDocument::fromJson(reply->peek(maxErrorBytes));
            if (response.object().value(QStringLiteral("error")).toString() == QLatin1String("invalid_grant")) {
                m_grantRevoked = true;
                emit tokenRequestErrorOccurred(QAbstractOAuth::Error::ServerError, QStringLiteral("Saved Microsoft grant is no longer valid"));
                return;
            }
        }
        QOAuthOobReplyHandler::networkReplyFinished(reply);
    }

private:
    bool& m_grantRevoked;
};

} // namespace


MSAStep::MSAStep(AccountData* data, bool silent)
    : MSAStep(data, silent, APPLICATION->getMSAClientID(), APPLICATION->network())
{}

MSAStep::MSAStep(AccountData* data, bool silent, const QString& clientId, QNetworkAccessManager* network)
    : AuthStep(data), m_silent(silent), m_clientId(clientId)
{
    if (!silent && !m_clientId.isEmpty()) {
        // Loopback only, even when a VPN adapter exists. A random port is normal
        // for desktop OAuth; register the localhost URI, not a particular port.
        auto* handler = new QOAuthHttpServerReplyHandler(QHostAddress::LocalHost, 0, this);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        handler->setCallbackHost(QStringLiteral("localhost"));
#endif
        handler->setCallbackText(tr("Sign-in finished. You can close this tab and return to Svin Launcher."));
        m_oauth2.setReplyHandler(handler);
    } else if (silent) {
        // Refresh needs a token-reply parser only, never a browser or local listener.
        m_oauth2.setReplyHandler(new RefreshReplyHandler(m_grantRevoked, this));
    }
    m_oauth2.setPkceMethod(QOAuth2AuthorizationCodeFlow::PkceMethod::S256);
    m_oauth2.setAuthorizationUrl(QUrl("https://login.microsoftonline.com/consumers/oauth2/v2.0/authorize"));
    m_oauth2.setAccessTokenUrl(QUrl("https://login.microsoftonline.com/consumers/oauth2/v2.0/token"));
    m_oauth2.setScope("XboxLive.SignIn XboxLive.offline_access");
    m_oauth2.setClientIdentifier(m_clientId);
    m_oauth2.setNetworkAccessManager(network);

    connect(&m_oauth2, &QOAuth2AuthorizationCodeFlow::granted, this, [this] {
        if (m_oauth2.token().isEmpty() || m_oauth2.refreshToken().isEmpty()) {
            emit finished(m_silent ? AccountTaskState::STATE_DISABLED : AccountTaskState::STATE_FAILED_HARD,
                          tr("Microsoft returned an incomplete sign-in response."));
            return;
        }
        m_data->msaClientID = m_oauth2.clientIdentifier();
        m_data->msaToken.issueInstant = QDateTime::currentDateTimeUtc();
        m_data->msaToken.notAfter = m_oauth2.expirationAt();
        m_data->msaToken.extra.clear(); // No raw OAuth response in the portable account store.
        m_data->msaToken.refresh_token = m_oauth2.refreshToken();
        m_data->msaToken.token = m_oauth2.token();
        emit finished(AccountTaskState::STATE_WORKING, tr("Got MSA token"));
    });
    connect(&m_oauth2, &QOAuth2AuthorizationCodeFlow::authorizeWithBrowser, this, &MSAStep::authorizeWithBrowser);
    connect(&m_oauth2, &QOAuth2AuthorizationCodeFlow::error, this,
            [this](const QString& name, const QString&, const QUrl&) {
                // Qt follows this detail signal with requestFailed. Finish exactly once;
                // do not log server-provided descriptions or callback URLs.
                m_grantRevoked = name == QStringLiteral("invalid_grant");
            });
    connect(&m_oauth2, &QOAuth2AuthorizationCodeFlow::requestFailed, this, [this](const QAbstractOAuth2::Error err) {
        auto state = AccountTaskState::STATE_FAILED_HARD;
        if (m_silent || m_oauth2.status() == QAbstractOAuth::Status::Granted) {
            if (m_silent && m_grantRevoked)
                state = AccountTaskState::STATE_DISABLED;
            else if (err == QAbstractOAuth2::Error::NetworkError)
                state = AccountTaskState::STATE_OFFLINE;
            else
                state = AccountTaskState::STATE_FAILED_SOFT;
        }
        const auto message = m_silent ? tr("Failed to refresh token.") : tr("Microsoft user authentication failed.");
        qWarning() << message;
        emit finished(state, message);
    });
}

QString MSAStep::describe()
{
    return tr("Logging in with Microsoft account.");
}

void MSAStep::perform()
{
    m_grantRevoked = false;
    if (m_clientId.isEmpty()) {
        emit finished(AccountTaskState::STATE_DISABLED, tr("Microsoft sign-in is not configured for Svin Launcher."));
        return;
    }
    if (m_silent) {
        if (m_data->msaClientID.compare(m_clientId, Qt::CaseInsensitive) != 0) {
            emit finished(AccountTaskState::STATE_DISABLED,
                          tr("Microsoft user authentication failed - client identification has changed."));
            return;
        }
        if (m_data->msaToken.refresh_token.isEmpty()) {
            emit finished(AccountTaskState::STATE_DISABLED, tr("Microsoft user authentication failed - refresh token is empty."));
            return;
        }
        m_oauth2.setModifyParametersFunction([](QAbstractOAuth::Stage stage, QMultiMap<QString, QVariant>* map) {
            map->remove(QStringLiteral("client_secret")); // Desktop clients have no secret.
            if (stage == QAbstractOAuth::Stage::RefreshingAccessToken)
                map->remove(QStringLiteral("redirect_uri")); // No callback during a refresh-token grant.
        });
        m_oauth2.setRefreshToken(m_data->msaToken.refresh_token);
        m_oauth2.refreshAccessToken();
    } else {
        m_oauth2.setModifyParametersFunction(
            [](QAbstractOAuth::Stage stage, QMultiMap<QString, QVariant>* map) {
                map->remove(QStringLiteral("client_secret"));
                if (stage == QAbstractOAuth::Stage::RequestingAuthorization)
                    map->insert("prompt", "select_account");
            });

        const auto internalId = m_data->internalId;
        *m_data = AccountData();
        m_data->internalId = internalId;
        m_data->msaClientID = m_clientId;
        m_oauth2.grant();
    }
}
