// Meridien's IndexedDB: an in-process IDB server (sqlite backed) that keeps its databases in ENVARC:Meridien/IndexedDB.
// Pages and Web Workers both reach it through the page's DatabaseProvider.
#include "config.h"

#include "InProcessIDBServer.h"
#include <WebCore/DatabaseProvider.h>
#include <WebCore/IDBConnectionToServer.h>
#include <pal/SessionID.h>
#include <wtf/HashMap.h>
#include <wtf/Lock.h>
#include <wtf/text/WTFString.h>
#include <sys/stat.h>

namespace WebCore {

class SanpDatabaseProvider final : public DatabaseProvider {
public:
    IDBClient::IDBConnectionToServer& idbConnectionToServerForSession(PAL::SessionID sessionID) final
    {
        Locker locker { m_lock };
        return m_servers.ensure(sessionID, [&] {
            if (sessionID.isEphemeral())
                return InProcessIDBServer::create(sessionID);
            mkdir("ENVARC:Meridien", 0777);
            mkdir("ENVARC:Meridien/IndexedDB", 0777);
            return InProcessIDBServer::create(sessionID, "ENVARC:Meridien/IndexedDB"_s);
        }).iterator->value->connectionToServer();
    }

private:
    Lock m_lock;
    HashMap<PAL::SessionID, RefPtr<InProcessIDBServer>> m_servers WTF_GUARDED_BY_LOCK(m_lock);
};

Ref<DatabaseProvider> makeSanpDatabaseProvider()
{
    return adoptRef(*new SanpDatabaseProvider);
}

} // namespace WebCore
