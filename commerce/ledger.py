"""One durable row per paid checkout. A row in the mail state is the outbox."""
from contextlib import closing, contextmanager
import hashlib
import hmac
from pathlib import Path
import re
import secrets
import sqlite3
import time

from . import licensing
from .payments import identifier, require


def commitment(job, recipient):
    """Bind one accepted license, mailbox and payment without keeping a plaintext address."""
    fields = (job["session"].encode("ascii"), job["intent"].encode("ascii"),
              recipient.encode("ascii"), job["attachment"])
    return hashlib.sha256(b"GW2VR-RECEIPT-1\0" + b"\0".join(fields)).digest()


class Ledger:
    lease_seconds = 120
    max_failures = 8
    redelivery_gap = 15 * 60
    redelivery_limit = 3

    def __init__(self, path, product, public_key):
        self.path = Path(path)
        if not self.path.is_absolute() or self.path.is_symlink():
            raise ValueError("Choose an absolute, private database path")
        self.product = product
        self.public_key = public_key
        # Prevent test and live workers, or different editions, sharing an outbox.
        scope = "|".join([str(product.live), product.link, product.price, product.product, public_key])
        with self.transaction() as db:
            db.execute("CREATE TABLE IF NOT EXISTS config (singleton INTEGER PRIMARY KEY CHECK(singleton=1), scope TEXT)")
            db.execute("INSERT OR IGNORE INTO config VALUES(1,?)", (scope,))
            if db.execute("SELECT scope FROM config").fetchone()[0] != scope:
                raise ValueError("Ledger scope mismatch")
            db.execute("""CREATE TABLE IF NOT EXISTS orders (
                session TEXT PRIMARY KEY, intent TEXT NOT NULL UNIQUE, event TEXT NOT NULL UNIQUE,
                stage TEXT NOT NULL CHECK(stage IN ('check','mail','sent','held','review')),
                attachment BLOB UNIQUE, recipient TEXT, failures INTEGER NOT NULL DEFAULT 0,
                due INTEGER NOT NULL DEFAULT 0, lease TEXT UNIQUE, lease_end INTEGER NOT NULL DEFAULT 0,
                reason TEXT,
                CHECK(stage != 'mail' OR (recipient IS NOT NULL AND attachment IS NOT NULL)))""")
            db.execute("CREATE INDEX IF NOT EXISTS ready ON orders(stage,due)")
            # A receipt is inserted once, on the original SMTP acceptance.
            # Older sent records must not be backfilled from a current address.
            db.execute("""CREATE TABLE IF NOT EXISTS receipts (
                session TEXT PRIMARY KEY REFERENCES orders(session),
                proof BLOB NOT NULL CHECK(length(proof)=32), accepted INTEGER NOT NULL)""")
            db.execute("""CREATE TRIGGER IF NOT EXISTS fixed_receipt BEFORE UPDATE ON receipts
                          BEGIN SELECT RAISE(ABORT,'Original receipt is immutable'); END""")
            # A pre-upgrade worker would interpret a queued resend as a
            # new order. Even that worker must not replace a delivered key.
            db.execute("""CREATE TRIGGER IF NOT EXISTS fixed_delivery
                          BEFORE UPDATE OF session,intent,attachment ON orders
                          WHEN EXISTS (SELECT 1 FROM receipts WHERE session=OLD.session)
                          BEGIN SELECT RAISE(ABORT,'Delivered license is immutable'); END""")
            db.execute("""CREATE TABLE IF NOT EXISTS redeliveries (
                request TEXT PRIMARY KEY, session TEXT REFERENCES orders(session),
                operator TEXT NOT NULL, requested INTEGER NOT NULL, finished INTEGER,
                state TEXT NOT NULL CHECK(state IN ('queued','sent','review','held','ineligible','limited')),
                submissions INTEGER NOT NULL DEFAULT 0, reason TEXT)""")
            db.execute("""CREATE UNIQUE INDEX IF NOT EXISTS active_redelivery
                          ON redeliveries(session) WHERE state='queued'""")
            db.execute("CREATE INDEX IF NOT EXISTS resend_history ON redeliveries(session,requested)")

    @contextmanager
    def transaction(self):
        with closing(sqlite3.connect(self.path, timeout=2)) as db, db:
            db.row_factory = sqlite3.Row
            db.execute("PRAGMA secure_delete=ON")
            db.execute("PRAGMA foreign_keys=ON")
            db.execute("BEGIN IMMEDIATE")
            yield db

    def enqueue(self, event, session, intent):
        with self.transaction() as db:
            db.execute("""INSERT INTO orders (event,session,intent,stage) VALUES(?,?,?,'check')
                          ON CONFLICT DO NOTHING""", (event, session, intent))

    def redeliver(self, session, request, operator, now):
        """Private command only. A case nonce can enqueue at most one delivery."""
        identifier(session, "cs_live_" if self.product.live else "cs_test_")
        require(isinstance(request, str) and re.fullmatch("[a-f0-9]{32}", request))
        require(isinstance(operator, str) and re.fullmatch("[A-Za-z0-9_-]{1,32}", operator))
        require(type(now) is int and now >= 0)
        with self.transaction() as db:
            if db.execute("SELECT 1 FROM redeliveries WHERE request=?", (request,)).fetchone():
                return "duplicate"
            order = db.execute("""SELECT o.stage,o.attachment,b.accepted FROM orders o
                                  LEFT JOIN receipts b USING(session) WHERE o.session=?""", (session,)).fetchone()
            state = "ineligible"
            if (order and order["stage"] == "sent" and order["accepted"] is not None and
                    licensing.verify(order["attachment"], self.public_key)):
                recent = db.execute("""SELECT count(*),max(finished) FROM redeliveries
                                       WHERE session=? AND state='sent' AND finished>?""",
                                    (session, now - 86400)).fetchone()
                last = max(order["accepted"], recent[1] or 0)
                if now - last < self.redelivery_gap or recent[0] >= self.redelivery_limit:
                    state = "limited"
                else:
                    state = "queued"
                    # Keep the exact file. The worker must fetch Stripe and
                    # match the immutable receipt before it can restore mail.
                    db.execute("""UPDATE orders SET stage='check', failures=0, due=0, lease=NULL,
                                  lease_end=0, reason=NULL, recipient=NULL WHERE session=?""", (session,))
            db.execute("""INSERT INTO redeliveries(request,session,operator,requested,finished,state)
                          VALUES(?,?,?,?,?,?)""",
                       (request, session if order else None, operator, now,
                        None if state == "queued" else now, state))
            return state

    def original(self, job, recipient):
        return (isinstance(job["proof"], bytes) and licensing.verify(job["attachment"], self.public_key)
                and hmac.compare_digest(job["proof"], commitment(job, recipient)))

    def hold(self, intent):
        # Only record an event for our own checkout. An earlier reversal
        # is also caught when we read the latest charge before fulfillment.
        with self.transaction() as db:
            db.execute("""UPDATE orders SET stage='held', recipient=NULL, lease=NULL,
                          reason='refund_or_dispute' WHERE intent=?""", (intent,))
            db.execute("""UPDATE redeliveries SET state='held', finished=?, reason='refund_or_dispute'
                          WHERE state='queued' AND session=(SELECT session FROM orders WHERE intent=?)""",
                       (int(time.time()), intent))

    def claim(self, now):
        with self.transaction() as db:
            job = db.execute("""SELECT o.*,b.proof,r.request AS redelivery FROM orders o
                                LEFT JOIN receipts b ON o.session=b.session
                                LEFT JOIN redeliveries r ON o.session=r.session AND r.state='queued'
                                WHERE o.stage IN ('check','mail') AND due<=? AND lease_end<=?
                                ORDER BY o.rowid LIMIT 1""",
                             (now, now)).fetchone()
            if job is None:
                return None
            token = secrets.token_hex(16)
            db.execute("UPDATE orders SET lease=?, lease_end=? WHERE session=?",
                       (token, now + self.lease_seconds, job["session"]))
            return dict(job, lease=token)

    def prepare(self, job, recipient, attachment):
        # The only transition that records a signature. Both bytes and
        # destination become durable in the same commit, before SMTP.
        with self.transaction() as db:
            if job["redelivery"]:
                require(self.original(job, recipient) and attachment == job["attachment"])
                db.execute("""UPDATE orders SET stage='mail', recipient=?, failures=0, reason=NULL,
                              lease=NULL, lease_end=0, due=0 WHERE lease=? AND stage='check'
                              AND attachment=?""", (recipient, job["lease"], attachment))
                return
            require(job["attachment"] is None and job["proof"] is None)
            db.execute("""UPDATE orders SET stage='mail', attachment=?, recipient=?, failures=0,
                          reason=NULL, lease=NULL, lease_end=0, due=0 WHERE lease=? AND stage='check'
                          AND attachment IS NULL""",
                       (attachment, recipient, job["lease"]))

    def sending(self, job, now):
        # Another worker or a reversal might have taken the lease during retrieval.
        with self.transaction() as db:
            found = db.execute("""UPDATE orders SET lease_end=? WHERE stage='mail'
                                  AND lease=? AND lease_end>? AND session=? AND intent=?
                                  AND recipient=? AND attachment=?""",
                               (now + self.lease_seconds, job["lease"], now, job["session"], job["intent"],
                                job["recipient"], job["attachment"])).rowcount
            if found and job["redelivery"]:
                found = db.execute("""UPDATE redeliveries SET submissions=submissions+1
                                      WHERE request=? AND session=? AND state='queued'
                                      AND EXISTS (SELECT 1 FROM receipts
                                                  WHERE session=redeliveries.session AND proof=?)""",
                                   (job["redelivery"], job["session"], job["proof"])).rowcount
            return found == 1

    def sent(self, job, now):
        with self.transaction() as db:
            accepted = db.execute("""UPDATE orders SET stage='sent', recipient=NULL, reason=NULL,
                                     lease=NULL, lease_end=0 WHERE lease=? AND stage='mail'""",
                                  (job["lease"],)).rowcount
            if not accepted:
                return
            if job["redelivery"]:
                db.execute("""UPDATE redeliveries SET state='sent',finished=? WHERE request=? AND state='queued'""",
                           (now, job["redelivery"]))
            else:
                db.execute("INSERT INTO receipts VALUES(?,?,?)",
                           (job["session"], commitment(job, job["recipient"]), now))

    def fail(self, job, now, reason, retry=False):
        failures = job["failures"] + 1
        stage = job["stage"] if retry and failures < self.max_failures else "review"
        due = now + min(3600, 60 * (2 ** (failures - 1)))
        with self.transaction() as db:
            changed = db.execute("""UPDATE orders SET stage=?, failures=?, due=?, reason=?, lease=NULL,
                                    lease_end=0, recipient=CASE WHEN ?='review' THEN NULL ELSE recipient END
                                    WHERE lease=?""", (stage, failures, due, reason, stage, job["lease"])).rowcount
            if changed and stage == "review" and job["redelivery"]:
                db.execute("""UPDATE redeliveries SET state='review',finished=?,reason=?
                              WHERE request=? AND state='queued'""", (now, reason, job["redelivery"]))

    def counts(self):
        with self.transaction() as db:
            return [(r["stage"], r["reason"], r["n"]) for r in db.execute(
                "SELECT stage,reason,count(*) AS n FROM orders GROUP BY stage,reason ORDER BY stage,reason")]

    def redelivery_counts(self):
        with self.transaction() as db:
            return [(r["state"], r["reason"], r["n"]) for r in db.execute(
                "SELECT state,reason,count(*) AS n FROM redeliveries GROUP BY state,reason ORDER BY state,reason")]
