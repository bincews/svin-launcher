#include "ClaimAccount.h"
#include <launch/LaunchTask.h>

#include "Application.h"
#include "minecraft/auth/AccountList.h"

ClaimAccount::ClaimAccount(LaunchTask* parent, AuthSessionPtr session) : LaunchStep(parent)
{
    if (session->launchMode == LaunchMode::Normal) {
        auto accounts = APPLICATION->accounts();
        // A local and a Microsoft account can have the same visible name. Lock the actual
        // authenticated profile so background refresh cannot invalidate the game's live token.
        const int row = session->uuid.isEmpty() ? -1 : accounts->findAccountByProfileId(session->uuid);
        if (row >= 0) {
            const auto candidate = accounts->at(row);
            if (candidate->typeString() == session->user_type)
                m_account = candidate;
        }
    }
}

void ClaimAccount::executeTask()
{
    if (m_account) {
        lock.reset(new UseLock(m_account.get()));
    }
    emitSucceeded();
}

void ClaimAccount::finalize()
{
    lock.reset();
}
