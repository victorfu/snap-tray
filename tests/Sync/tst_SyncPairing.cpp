#include "sync/CPacePairing.h"

#include <QtTest>

using namespace SnapTray::Sync;

class tst_SyncPairing : public QObject
{
    Q_OBJECT

private slots:
    void matchingCodesAgree();
    void differentCodesDisagree();
    void differentSessionsDisagree();
    void rejectsReflectedShare();
    void rejectsLowOrderShare();
    void rejectsMalformedShare();
    void confirmationTagsAreRoleBound();
    void ciphersInterlock();
    void noCiphersBeforeThePeerIsConfirmed();
    void onlyTheFirstTagIsCompared();
    void codeFormat();
};

void tst_SyncPairing::matchingCodesAgree()
{
    const QByteArray session(16, 's');
    CPacePairing initiator(PairingRole::Initiator, "482913", session);
    CPacePairing responder(PairingRole::Responder, "482913", session);
    QVERIFY(initiator.receivePeerShare(responder.share()));
    QVERIFY(responder.receivePeerShare(initiator.share()));
    QCOMPARE(initiator.sessionKeyForTesting(), responder.sessionKeyForTesting());
    QVERIFY(responder.verifyPeerConfirmation(initiator.confirmationTag()));
    QVERIFY(initiator.verifyPeerConfirmation(responder.confirmationTag()));
}

void tst_SyncPairing::differentCodesDisagree()
{
    const QByteArray session(16, 's');
    CPacePairing initiator(PairingRole::Initiator, "482913", session);
    CPacePairing responder(PairingRole::Responder, "482914", session);
    QVERIFY(initiator.receivePeerShare(responder.share()));
    QVERIFY(responder.receivePeerShare(initiator.share()));
    QVERIFY(initiator.sessionKeyForTesting() != responder.sessionKeyForTesting());
    QVERIFY(!responder.verifyPeerConfirmation(initiator.confirmationTag()));
    QVERIFY(!initiator.verifyPeerConfirmation(responder.confirmationTag()));
}

void tst_SyncPairing::differentSessionsDisagree()
{
    CPacePairing initiator(PairingRole::Initiator, "482913", QByteArray(16, 'a'));
    CPacePairing responder(PairingRole::Responder, "482913", QByteArray(16, 'b'));
    QVERIFY(initiator.receivePeerShare(responder.share()));
    QVERIFY(responder.receivePeerShare(initiator.share()));
    QVERIFY(!responder.verifyPeerConfirmation(initiator.confirmationTag()));
}

void tst_SyncPairing::rejectsReflectedShare()
{
    CPacePairing responder(PairingRole::Responder, "000000", QByteArray(16, 's'));
    QVERIFY(!responder.receivePeerShare(responder.share()));
    QVERIFY(!responder.hasSessionKey());
}

void tst_SyncPairing::rejectsLowOrderShare()
{
    CPacePairing responder(PairingRole::Responder, "000000", QByteArray(16, 's'));
    QVERIFY(!responder.receivePeerShare(QByteArray(32, '\0')));
    QVERIFY(!responder.hasSessionKey());
}

void tst_SyncPairing::rejectsMalformedShare()
{
    CPacePairing responder(PairingRole::Responder, "000000", QByteArray(16, 's'));
    QVERIFY(!responder.receivePeerShare(QByteArray(31, '\x09')));
}

void tst_SyncPairing::confirmationTagsAreRoleBound()
{
    // A tag must not be accepted back by the side that produced it, or an
    // attacker could simply echo it.
    const QByteArray session(16, 's');
    CPacePairing initiator(PairingRole::Initiator, "123456", session);
    CPacePairing responder(PairingRole::Responder, "123456", session);
    QVERIFY(initiator.receivePeerShare(responder.share()));
    QVERIFY(responder.receivePeerShare(initiator.share()));
    QVERIFY(!initiator.verifyPeerConfirmation(initiator.confirmationTag()));
    QVERIFY(initiator.confirmationTag() != responder.confirmationTag());
}

void tst_SyncPairing::ciphersInterlock()
{
    const QByteArray session(16, 's');
    CPacePairing initiator(PairingRole::Initiator, "123456", session);
    CPacePairing responder(PairingRole::Responder, "123456", session);
    QVERIFY(initiator.receivePeerShare(responder.share()));
    QVERIFY(responder.receivePeerShare(initiator.share()));
    QVERIFY(responder.verifyPeerConfirmation(initiator.confirmationTag()));
    QVERIFY(initiator.verifyPeerConfirmation(responder.confirmationTag()));
    auto a = initiator.ciphers();
    auto b = responder.ciphers();
    QVERIFY(a.has_value() && b.has_value());
    QCOMPARE(*b->receive.decryptWithAd({}, *a->send.encryptWithAd({}, "to responder")),
             QByteArray("to responder"));
    QCOMPARE(*a->receive.decryptWithAd({}, *b->send.encryptWithAd({}, "to initiator")),
             QByteArray("to initiator"));
}

void tst_SyncPairing::noCiphersBeforeThePeerIsConfirmed()
{
    // Keys must never exist for a peer that has not proven the code: before
    // any share they would not even depend on a secret.
    const QByteArray session(16, 's');
    CPacePairing initiator(PairingRole::Initiator, "123456", session);
    CPacePairing responder(PairingRole::Responder, "654321", session);
    QVERIFY(!responder.ciphers().has_value());
    QVERIFY(initiator.receivePeerShare(responder.share()));
    QVERIFY(responder.receivePeerShare(initiator.share()));
    QVERIFY(!responder.ciphers().has_value());
    QVERIFY(!responder.verifyPeerConfirmation(initiator.confirmationTag()));  // wrong code
    QVERIFY(!responder.isConfirmed());
    QVERIFY(!responder.ciphers().has_value());
}

void tst_SyncPairing::onlyTheFirstTagIsCompared()
{
    // One guess per run: after a wrong tag, even the right one is refused.
    const QByteArray session(16, 's');
    CPacePairing initiator(PairingRole::Initiator, "123456", session);
    CPacePairing responder(PairingRole::Responder, "123456", session);
    QVERIFY(initiator.receivePeerShare(responder.share()));
    QVERIFY(responder.receivePeerShare(initiator.share()));
    QVERIFY(!responder.verifyPeerConfirmation(QByteArray(32, 'x')));
    QVERIFY(!responder.verifyPeerConfirmation(initiator.confirmationTag()));
    QVERIFY(!responder.ciphers().has_value());
}

void tst_SyncPairing::codeFormat()
{
    for (int i = 0; i < 200; ++i) {
        const QByteArray code = CPacePairing::generateCode();
        QVERIFY2(CPacePairing::isWellFormedCode(code), code.constData());
    }
    QVERIFY(!CPacePairing::isWellFormedCode("12345"));
    QVERIFY(!CPacePairing::isWellFormedCode("12345a"));
    QVERIFY(!CPacePairing::isWellFormedCode("1234567"));
}

QTEST_GUILESS_MAIN(tst_SyncPairing)
#include "tst_SyncPairing.moc"
