#include "opensampl/arrangement_snapshot_mailbox.h"
#include <cassert>
#include <memory>
using namespace opensampl_arrangement;
int main() {
    ArrangementSnapshotMailbox mailbox;
    assert(mailbox.latest()==nullptr);
    for(size_t i=0;i<ArrangementSnapshotMailbox::capacity;++i) {
        auto snapshot=std::make_shared<Arrangement>();
        Track t; t.id=0; t.name="Track"; t.gain=float(i);
        snapshot->tracks.push_back(t);
        assert(mailbox.publish(snapshot));
        assert(mailbox.latest()->tracks[0].gain==float(i));
    }
    assert(!mailbox.publish(std::make_shared<Arrangement>()));
    assert(mailbox.revision()==int(ArrangementSnapshotMailbox::capacity-1));
    mailbox.acknowledge(mailbox.revision());
    auto next=std::make_shared<Arrangement>();
    next->tracks.push_back(Track{});
    assert(mailbox.publish(next));
    assert(mailbox.revision()==int(ArrangementSnapshotMailbox::capacity));
    assert(mailbox.latest()==next.get());
    // The acknowledged snapshot remains pinned until a later one is applied.
    for(int i=0;i<100;++i) {
        mailbox.acknowledge(mailbox.revision());
        assert(mailbox.publish(std::make_shared<Arrangement>()));
    }
}
