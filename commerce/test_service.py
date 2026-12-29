"""Offline protocol fixtures. No environment credentials, listeners or live providers."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import redirect_stderr, redirect_stdout
from copy import deepcopy
from email import policy
from email.parser import BytesParser
import hashlib
import hmac
from io import BytesIO, StringIO
import json
import os
from pathlib import Path
import secrets
import smtplib
import sqlite3
import tempfile
import time
import unittest
from unittest.mock import Mock, patch

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils
import stripe

from . import host, licensing
from .ledger import Ledger
from .payments import Product, SKU
from .service import Webhook, Worker


def checkout_fixture():
    return {
        "id": "cs_test_one", "object": "checkout.session", "livemode": False,
        "payment_link": "plink_one", "mode": "payment", "payment_status": "paid",
        "status": "complete", "ui_mode": "hosted_page", "metadata": {"sku": SKU},
        "amount_subtotal": 999, "amount_total": 999, "currency": "usd",
        "customer_details": {"email": "test+buyer@example.invalid"},
        "payment_intent": {"object": "payment_intent", "id": "pi_one", "livemode": False,
                           "status": "succeeded", "currency": "usd", "amount": 999, "amount_received": 999,
                           "latest_charge": {
                               "object": "charge", "livemode": False, "payment_intent": "pi_one",
                               "currency": "usd", "amount": 999, "amount_captured": 999, "amount_refunded": 0,
                               "paid": True, "captured": True, "refunded": False, "disputed": False,
                               "status": "succeeded"}},
        "line_items": {"object": "list", "has_more": False, "data": [{
            "object": "item", "quantity": 1, "amount_total": 999, "amount_subtotal": 999,
            "amount_tax": 0, "amount_discount": 0, "currency": "usd",
            "price": {"object": "price", "id": "price_one", "product": "prod_one", "livemode": False,
                      "currency": "usd", "type": "one_time", "unit_amount": 999,
                      "recurring": None, "billing_scheme": "per_unit"}}]},
    }


class Offline(unittest.TestCase):
    def setUp(self):
        for target in ("socket.socket.connect", "socket.getaddrinfo", "smtplib.SMTP_SSL", "stripe.StripeClient"):
            blocked = patch(target, side_effect=AssertionError("External adapter in offline suite"))
            blocked.start()
            self.addCleanup(blocked.stop)
        temporary = tempfile.TemporaryDirectory(prefix="gw2vr-test-")
        self.addCleanup(temporary.cleanup)
        self.path = Path(temporary.name) / "isolated.sqlite"
        self.product = Product("plink_one", "price_one", "prod_one")
        self.key = ec.generate_private_key(ec.SECP256R1())
        self.pin = licensing.public_hex(self.key.public_key())
        self.secret = "whsec_" + secrets.token_hex(32)
        self.ledger = Ledger(self.path, self.product, self.pin)
        self.hook = Webhook(self.ledger, self.secret)
        self.clock = 1000000
        self.checkout = checkout_fixture()
        snapshot = deepcopy(self.checkout)
        del snapshot["line_items"]
        snapshot["payment_intent"] = "pi_one"
        self.event = {"id": "evt_one", "object": "event", "livemode": False,
                      "type": "checkout.session.completed", "data": {"object": snapshot}}
        self.retrieve = Mock(return_value=self.checkout)
        self.send = Mock()
        self.worker = Worker(self.ledger, self.key, self.retrieve, self.send,
                             "orders@example.invalid", lambda: self.clock)

    def post(self, event=None, *, raw=None, stamp=None, **extra):
        if raw is None:
            raw = json.dumps(event or self.event, indent=2).encode()
        if stamp is None:
            stamp = int(time.time())
        signature = hmac.new(self.secret.encode(), str(stamp).encode() + b"." + raw, hashlib.sha256)
        env = dict(PATH_INFO="/stripe/webhook", REQUEST_METHOD="POST", CONTENT_TYPE="application/json",
                   CONTENT_LENGTH=str(len(raw)), HTTP_STRIPE_SIGNATURE=f"t={stamp},v1={signature.hexdigest()}")
        env["wsgi.input"] = BytesIO(raw)
        env.update(extra)
        status = []
        self.assertEqual(self.hook(env, lambda code, headers: status.append(code)), [b""])
        return int(status[0].split()[0])

    def row(self):
        with self.ledger.transaction() as db:
            return dict(db.execute("SELECT * FROM orders").fetchone())

    def delivered(self, suffix="one"):
        self.checkout = checkout_fixture()
        session, intent = "cs_test_" + suffix, "pi_" + suffix
        self.checkout["id"] = session
        self.checkout["payment_intent"]["id"] = intent
        self.checkout["payment_intent"]["latest_charge"]["payment_intent"] = intent
        self.retrieve.return_value = self.checkout
        event = deepcopy(self.event)
        event["id"] = "evt_" + suffix
        event["data"]["object"].update(id=session, payment_intent=intent)
        self.assertEqual(self.post(event), 204)
        self.assertTrue(self.worker.once())
        self.assertTrue(self.worker.once())
        self.send.assert_called_once()
        original = self.send.call_args.args[0]
        self.send.reset_mock()
        self.retrieve.reset_mock()
        self.clock += self.ledger.redelivery_gap
        return session, original

    def audit(self, request):
        with self.ledger.transaction() as db:
            return dict(db.execute("SELECT * FROM redeliveries WHERE request=?", (request,)).fetchone())

    def test_inert_default_and_isolation(self):
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(RuntimeError):
                host.application()
            with self.assertRaises(RuntimeError):
                host.make_worker()
        with self.assertRaises(ValueError):
            Ledger(self.path, Product("plink_one", "price_one", "prod_one", live=True), self.pin)
        with self.assertRaises(ValueError):
            Ledger(self.path, self.product, "0" * 128)
        with self.assertRaises(ValueError):
            Ledger("relative.sqlite", self.product, self.pin)

    def test_webhook_signature_and_request_limits(self):
        self.assertEqual(self.post(PATH_INFO="/"), 404)
        self.assertEqual(self.post(REQUEST_METHOD="GET"), 405)
        self.assertEqual(self.post(CONTENT_TYPE="text/plain"), 415)
        self.assertEqual(self.post(CONTENT_LENGTH=""), 411)
        self.assertEqual(self.post(CONTENT_LENGTH="500000"), 413)
        self.assertEqual(self.post(HTTP_STRIPE_SIGNATURE=""), 400)
        self.assertEqual(self.post(HTTP_STRIPE_SIGNATURE=f"t={int(time.time())},v1=wrong"), 400)
        self.assertEqual(self.post(stamp=int(time.time()) - 3600), 400)
        self.assertEqual(self.post(stamp=int(time.time()) + 3600), 400)
        self.assertEqual(self.post(raw=b"{malformed"), 400)
        tampered = json.dumps(self.event, indent=2).replace("999", "998").encode()
        self.assertEqual(self.post(**{"wsgi.input": BytesIO(tampered)}), 400)
        self.assertFalse(self.ledger.counts())
        self.retrieve.assert_not_called()

    def test_bad_snapshot_and_unrelated_events(self):
        for fields in [{"livemode": True}, {"id": "not-an-event"}, {"account": "acct_fake"},
                       {"context": "another"}, {"type": "customer.created"}]:
            self.assertEqual(self.post({**self.event, **fields}), 204)
        for field, value in [
            ("id", "cs_live_one"), ("livemode", True), ("payment_link", "plink_wrong"),
            ("metadata", {}), ("metadata", {"sku": "different"}), ("currency", "eur"),
            ("amount_total", 998), ("amount_subtotal", 999.0), ("payment_status", "no_payment_required"),
            ("status", "open"), ("mode", "subscription"), ("subscription", "sub_other"),
            ("ui_mode", "embedded_page"), ("payment_intent", None), ("line_items", {})]:
            event = deepcopy(self.event)
            event["data"]["object"][field] = value
            with self.subTest(field=field):
                self.assertEqual(self.post(event), 204)
                self.assertFalse(self.ledger.counts())
        self.retrieve.assert_not_called()
        self.send.assert_not_called()

    def test_delayed_payment_and_durable_dedup(self):
        unpaid = deepcopy(self.event)
        unpaid["data"]["object"]["payment_status"] = "unpaid"
        self.assertEqual(self.post(unpaid), 204)
        self.assertFalse(self.ledger.counts())
        later = dict(self.event, id="evt_later", type="checkout.session.async_payment_succeeded")
        self.assertEqual(self.post(later), 204)
        self.assertEqual(self.post(self.event), 204)
        self.assertEqual(self.ledger.counts(), [("check", None, 1)])
        self.retrieve.assert_not_called()
        self.assertTrue(self.worker.once())
        self.send.assert_not_called()
        row = self.row()
        self.assertEqual(row["stage"], "mail")
        self.assertTrue(licensing.verify(row["attachment"], self.pin))
        self.assertTrue(self.worker.once())
        self.send.assert_called_once()
        self.hook = Webhook(Ledger(self.path, self.product, self.pin), self.secret)
        self.assertEqual(self.post(later), 204)
        self.assertFalse(self.worker.once())
        self.assertEqual(self.ledger.counts(), [("sent", None, 1)])
        self.assertIsNone(self.row()["recipient"])

    def test_authoritative_checkout_check(self):
        for field, value in [
            ("id", "cs_test_other"), ("payment_status", "unpaid"), ("currency", "gbp"),
            ("metadata.sku", "other"), ("line_items.has_more", True),
            ("line_items.data", []), ("line_items.data", [{}] * 2),
            ("line.quantity", 2), ("line.quantity", True), ("line.amount_total", 1000),
            ("line.currency", "cad"), ("line.price.id", "price_fake"),
            ("line.price.product", "prod_another"), ("line.price.unit_amount", 998),
            ("line.price.type", "recurring"), ("line.price.recurring", {}),
            ("line.price.metadata", {"sku": "wrong"}), ("line.metadata", {"sku": "wrong"}),
            ("line.price.livemode", True), ("line.amount_discount", 1), ("line.amount_tax", 1),
            ("payment_intent.id", "pi_other"), ("payment_intent.amount_received", 900),
            ("payment_intent.status", "processing"), ("payment_intent.metadata", {"sku": "other"}),
            ("charge.metadata", {"sku": "other"}), ("charge.disputed", True),
            ("charge.refunded", True), ("charge.amount_refunded", 1), ("charge.paid", False),
            ("charge.captured", False), ("charge.currency", "eur"), ("customer_details.email", None),
            ("customer_details.email", "x@example.invalid\r\nBcc: other@example.invalid"),
            ("customer_details.email", "a@example.invalid,b@example.invalid")]:
            sample = deepcopy(self.checkout)
            path = field.split(".")
            parent = sample
            if path[0] == "line":
                parent = sample["line_items"]["data"][0]
                path.pop(0)
            if path[0] == "charge":
                parent = sample["payment_intent"]["latest_charge"]
                path.pop(0)
            for part in path[:-1]:
                parent = parent[part]
            parent[path[-1]] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.product.recipient(sample, "cs_test_one", "pi_one")
        self.checkout["line_items"]["has_more"] = True
        self.post()
        self.worker.once()
        self.assertEqual(self.ledger.counts(), [("review", "validation", 1)])
        self.assertIsNone(self.row()["attachment"])
        self.send.assert_not_called()

    def test_stripe_sdk_request_shape(self):
        client = Mock()
        retrieve = client.v1.checkout.sessions.retrieve
        retrieve.return_value = stripe.StripeObject.construct_from(self.checkout, None)
        result = host.fetcher(client)("cs_test_one")
        retrieve.assert_called_once_with("cs_test_one", params={"expand": ["line_items", "payment_intent.latest_charge"]})
        self.assertEqual(self.product.recipient(result, "cs_test_one", "pi_one"), "test+buyer@example.invalid")

    def test_ledger_failure_needs_redelivery(self):
        with patch.object(self.ledger, "enqueue", side_effect=sqlite3.OperationalError()):
            self.assertEqual(self.post(), 503)
        self.assertFalse(self.ledger.counts())

    def test_retries_reuse_file_and_message(self):
        self.post()
        self.retrieve.side_effect = TimeoutError()
        self.assertTrue(self.worker.once())
        self.assertFalse(self.worker.once())
        self.assertIsNone(self.row()["attachment"])
        self.clock += 60
        self.retrieve.side_effect = None
        self.worker.once()
        durable = self.row()["attachment"]
        self.send.side_effect = smtplib.SMTPException("synthetic")
        self.worker.once()
        self.assertEqual(self.ledger.counts(), [("mail", "provider", 1)])
        self.clock += 59
        self.assertFalse(self.worker.once())
        self.send.side_effect = None
        self.clock += 1
        self.assertTrue(self.worker.once())
        self.assertEqual(self.send.call_count, 2)
        first, second = [c.args[0] for c in self.send.call_args_list]
        self.assertEqual(first["Message-ID"], second["Message-ID"])
        for mail in (first, second):
            parsed = BytesParser(policy=policy.default).parsebytes(mail.as_bytes())
            self.assertEqual(parsed["To"], "test+buyer@example.invalid")
            attachment, = parsed.iter_attachments()
            self.assertTrue(attachment.get_filename().endswith(".gw2vrlicense"))
            self.assertEqual(attachment.get_payload(decode=True), durable)
            self.assertNotIn(b"@", durable)
        self.assertFalse(self.worker.once())

    def test_bounded_retries(self):
        self.post()
        self.worker.once()
        self.send.side_effect = TimeoutError()
        for _ in range(self.ledger.max_failures):
            self.assertTrue(self.worker.once())
            self.clock += 7200
        self.assertEqual(self.ledger.counts(), [("review", "provider", 1)])
        self.assertIsNone(self.row()["recipient"])
        self.assertFalse(self.worker.once())

    def test_recipient_change(self):
        self.post()
        self.worker.once()
        self.checkout["customer_details"]["email"] = "different@example.invalid"
        self.worker.once()
        self.send.assert_not_called()
        self.assertEqual(self.ledger.counts(), [("review", "validation", 1)])

    def test_modified_attachment_is_never_sent(self):
        self.post()
        self.worker.once()
        with self.ledger.transaction() as db:
            db.execute("UPDATE orders SET attachment=?", (b"untrusted",))
        self.worker.once()
        self.send.assert_not_called()
        self.assertEqual(self.ledger.counts(), [("review", "validation", 1)])

    def test_distinct_sessions_cannot_claim_same_payment(self):
        self.post()
        duplicate = deepcopy(self.event)
        duplicate["id"] = "evt_second"
        duplicate["data"]["object"]["id"] = "cs_test_other"
        self.post(duplicate)
        duplicate["id"] = self.event["id"]
        duplicate["data"]["object"]["payment_intent"] = "pi_another"
        self.post(duplicate)
        self.assertEqual(self.ledger.counts(), [("check", None, 1)])
        self.assertEqual(self.row()["session"], "cs_test_one")

    def test_refund_and_dispute_block_unsent_mail(self):
        self.post()
        self.worker.once()
        for kind, obj in [("charge.dispute.created", "dispute"), ("charge.refunded", "charge")]:
            hold = {"object": obj, "livemode": False, "payment_intent": "pi_one"}
            self.assertEqual(self.post(dict(self.event, type=kind, id="evt_hold", data={"object": hold})), 204)
            self.assertEqual(self.ledger.counts(), [("held", "refund_or_dispute", 1)])
            self.assertFalse(self.worker.once())
        self.send.assert_not_called()

    def test_expired_lease_and_concurrency(self):
        with ThreadPoolExecutor(max_workers=4) as pool:
            self.assertEqual(list(pool.map(self.post, [self.event] * 12)), [204] * 12)
            job = self.ledger.claim(self.clock)
            self.assertFalse(self.worker.once())
            self.clock += self.ledger.lease_seconds
            list(pool.map(lambda _: self.worker.once(), range(12)))
        self.ledger.fail(job, self.clock, "stale")
        self.assertEqual(self.ledger.counts(), [("sent", None, 1)])
        self.send.assert_called_once()

    def test_operator_command_reuses_original_license_and_recipient(self):
        session, original = self.delivered()
        request = secrets.token_hex(16)
        log = StringIO()
        with (patch.object(host, "live_ledger", return_value=self.ledger),
              patch.dict(os.environ, {"GW2VR_OPERATOR": "desk1"}, clear=True),
              patch("sys.argv", ["host", "redeliver"]),
              patch("sys.stdin", StringIO(f"{session} {request}\n")),
              redirect_stdout(log), redirect_stderr(log)):
            self.assertEqual(host.main(), 0)
        self.assertEqual(log.getvalue(), "Redelivery queued\n")
        self.assertEqual(self.audit(request)["operator"], "desk1")
        self.retrieve.assert_not_called()
        self.send.assert_not_called()
        self.assertIsNone(self.row()["recipient"])
        with patch.object(licensing, "issue", side_effect=AssertionError("must not issue a replacement")):
            self.assertTrue(self.worker.once())
            self.assertEqual(self.row()["stage"], "mail")
            self.assertTrue(self.worker.once())
        self.assertEqual(self.retrieve.call_count, 2)
        self.send.assert_called_once()
        resent = self.send.call_args.args[0]
        self.assertEqual(resent["To"], original["To"])
        self.assertNotEqual(resent["Message-ID"], original["Message-ID"])
        self.assertNotIn(request, str(resent))
        first, = original.iter_attachments()
        second, = resent.iter_attachments()
        self.assertEqual(first.get_payload(decode=True), second.get_payload(decode=True))
        self.assertIsNone(self.row()["recipient"])
        self.assertEqual(self.ledger.redelivery_counts(), [("sent", None, 1)])
        self.assertEqual(self.audit(request)["submissions"], 1)
        reopened = Ledger(self.path, self.product, self.pin)
        self.assertEqual(reopened.redeliver(session, request, "desk2", self.clock + 86400), "duplicate")
        self.assertFalse(self.worker.once())

    def test_redelivery_excludes_unknown_unpaid_legacy_and_bad_inputs(self):
        self.assertEqual(self.post(PATH_INFO="/redeliver"), 404)
        request = secrets.token_hex(16)
        self.assertEqual(self.ledger.redeliver("cs_test_unknown", request, "desk", self.clock), "ineligible")
        self.assertIsNone(self.audit(request)["session"])
        self.assertEqual(self.post(), 204)
        self.assertEqual(self.ledger.redeliver("cs_test_one", secrets.token_hex(16), "desk", self.clock),
                         "ineligible")
        session, _ = self.delivered()
        for fields in [("cs_live_wrong", request, "desk"), (session, "x@example.invalid", "desk"),
                       (session, request, "x@example.invalid"), (session + "\n", request, "desk")]:
            with self.assertRaises(ValueError):
                self.ledger.redeliver(*fields, self.clock)
        with self.assertRaises(sqlite3.IntegrityError), self.ledger.transaction() as db:
            db.execute("UPDATE receipts SET proof=?", (b"x" * 32,))
        with self.ledger.transaction() as db:
            # Simulate an order completed before the receipt table existed.
            db.execute("DELETE FROM receipts")
        self.assertEqual(self.ledger.redeliver(session, secrets.token_hex(16), "desk", self.clock), "ineligible")
        self.assertFalse(self.worker.once())
        self.retrieve.assert_not_called()
        self.send.assert_not_called()
        log = StringIO()
        with (patch.object(host, "live_ledger", return_value=self.ledger),
              patch.dict(os.environ, {"GW2VR_OPERATOR": "desk"}, clear=True),
              patch("sys.argv", ["host", "redeliver"]),
              patch("sys.stdin", StringIO(f"{session} {request} x@example.invalid\n")),
              redirect_stdout(log), redirect_stderr(log)):
            self.assertEqual(host.main(), 1)
        self.assertNotIn(session, log.getvalue())
        self.assertNotIn("example.invalid", log.getvalue())

    def test_redelivery_checks_authoritative_payment_and_mailbox(self):
        for i, (where, field, bad) in enumerate([
            ("customer", "email", "changed@example.invalid"), ("session", "payment_status", "unpaid"),
            ("session", "payment_link", "plink_changed"), ("price", "id", "price_other"),
            ("price", "product", "prod_other"), ("intent", "id", "pi_other"),
            ("intent", "amount_received", 998), ("charge", "amount_refunded", 1),
            ("charge", "disputed", True), ("charge", "refunded", True),
        ]):
            with self.subTest(field=field):
                session, _ = self.delivered(str(i))
                request = secrets.token_hex(16)
                self.assertEqual(self.ledger.redeliver(session, request, "desk", self.clock), "queued")
                targets = {"customer": self.checkout["customer_details"], "session": self.checkout,
                           "price": self.checkout["line_items"]["data"][0]["price"],
                           "intent": self.checkout["payment_intent"],
                           "charge": self.checkout["payment_intent"]["latest_charge"]}
                targets[where][field] = bad
                self.assertTrue(self.worker.once())
                self.assertFalse(self.worker.once())
                self.assertEqual(self.audit(request)["state"], "review")
                self.assertEqual(self.audit(request)["reason"], "validation")
                self.send.assert_not_called()

    def test_delivered_file_cannot_be_replaced_by_an_older_worker(self):
        session, _ = self.delivered()
        request = secrets.token_hex(16)
        self.assertEqual(self.ledger.redeliver(session, request, "desk", self.clock), "queued")
        with self.assertRaises(sqlite3.IntegrityError), self.ledger.transaction() as db:
            db.execute("""UPDATE orders SET stage='mail', attachment=?, recipient=?
                          WHERE session=? AND stage='check'""",
                       (licensing.issue(self.key), "other@example.invalid", session))
        self.assertEqual(self.row()["stage"], "check")
        self.assertTrue(self.worker.once())
        self.assertTrue(self.worker.once())
        self.assertEqual(self.audit(request)["state"], "sent")
        self.send.assert_called_once()

    def test_redelivery_refuses_another_genuine_key_or_missing_attachment(self):
        # Simulate damaged storage independent of the SQLite write guard.
        with self.ledger.transaction() as db:
            db.execute("DROP TRIGGER fixed_delivery")
        replacement = licensing.issue(self.key)
        for i, changed in enumerate([replacement, None, b"damaged"]):
            session, _ = self.delivered(str(i))
            request = secrets.token_hex(16)
            self.assertEqual(self.ledger.redeliver(session, request, "desk", self.clock), "queued")
            with self.ledger.transaction() as db:
                db.execute("UPDATE orders SET attachment=? WHERE session=?", (changed, session))
            with patch.object(licensing, "issue", side_effect=AssertionError("unexpected reissue")):
                self.assertTrue(self.worker.once())
            self.assertEqual(self.audit(request)["state"], "review")
            self.send.assert_not_called()

    def test_redelivery_rechecks_immediately_before_mail_and_honors_hold(self):
        for i in range(2):
            session, _ = self.delivered(str(i))
            request = secrets.token_hex(16)
            self.assertEqual(self.ledger.redeliver(session, request, "desk", self.clock), "queued")
            self.assertTrue(self.worker.once())
            if i:
                def reversed_during_read(_):
                    self.ledger.hold("pi_1")
                    return self.checkout
                self.retrieve.side_effect = reversed_during_read
            else:
                self.checkout["customer_details"]["email"] = "changed@example.invalid"
            self.assertTrue(self.worker.once())
            self.send.assert_not_called()
            self.assertEqual(self.audit(request)["state"], "held" if i else "review")
            self.assertEqual(self.ledger.redeliver(session, secrets.token_hex(16), "desk", self.clock + 86400),
                             "ineligible")

    def test_redelivery_lease_retries_keep_one_message(self):
        session, _ = self.delivered()
        request = secrets.token_hex(16)
        self.assertEqual(self.ledger.redeliver(session, request, "desk", self.clock), "queued")
        stale = self.ledger.claim(self.clock)
        self.clock += self.ledger.lease_seconds
        self.assertTrue(self.worker.once())
        self.ledger.fail(stale, self.clock, "stale")
        self.assertEqual(self.audit(request)["state"], "queued")
        self.send.side_effect = TimeoutError()
        self.assertTrue(self.worker.once())
        self.assertFalse(self.worker.once())
        self.clock += 60
        self.send.side_effect = None
        self.assertTrue(self.worker.once())
        first, second = [c.args[0] for c in self.send.call_args_list]
        self.assertEqual(first["Message-ID"], second["Message-ID"])
        self.assertEqual(self.audit(request)["submissions"], 2)
        self.assertEqual(self.audit(request)["state"], "sent")
        self.assertEqual(self.retrieve.call_count, 3)

    def test_redelivery_cooldown_daily_cap_and_duplicate_requests(self):
        session, _ = self.delivered()
        request = secrets.token_hex(16)
        self.assertEqual(self.ledger.redeliver(session, secrets.token_hex(16), "desk", self.clock - 1), "limited")
        with ThreadPoolExecutor(max_workers=4) as pool:
            results = list(pool.map(lambda _: self.ledger.redeliver(session, request, "desk", self.clock), range(8)))
        self.assertCountEqual(results, ["queued"] + ["duplicate"] * 7)
        self.assertEqual(self.ledger.redeliver(session, secrets.token_hex(16), "desk", self.clock), "ineligible")
        for i in range(self.ledger.redelivery_limit):
            if i:
                self.assertEqual(self.ledger.redeliver(session, secrets.token_hex(16), "desk", self.clock), "queued")
            self.assertTrue(self.worker.once())
            self.assertTrue(self.worker.once())
            self.assertEqual(self.ledger.redeliver(session, secrets.token_hex(16), "desk", self.clock), "limited")
            self.clock += self.ledger.redelivery_gap
        self.assertEqual(self.send.call_count, self.ledger.redelivery_limit)
        self.assertEqual(self.ledger.redeliver(session, secrets.token_hex(16), "desk", self.clock), "limited")
        self.assertEqual(self.ledger.redeliver(session, secrets.token_hex(16), "desk", self.clock + 86400), "queued")

    def test_exact_file_format_and_separate_keys(self):
        data = licensing.issue(self.key)
        self.assertEqual(len(data), 174)
        self.assertRegex(data, rb"^GW2VR-PRO-1\n[0-9a-f]{32}\n[0-9a-f]{128}\n\Z")
        payload, raw = data[:-1].rsplit(b"\n", 1)
        der = utils.encode_dss_signature(int(raw[:64], 16), int(raw[64:], 16))
        self.key.public_key().verify(der, payload + b"\n", ec.ECDSA(hashes.SHA256()))
        other = licensing.public_hex(ec.generate_private_key(ec.SECP256R1()).public_key())
        self.assertFalse(licensing.verify(data, other))
        for changed in (data[:-1], data + b"\n", data.replace(b"\n", b"\r\n"), data.upper(),
                        data[:12] + (b"1" if data[12:13] == b"0" else b"0") + data[13:]):
            self.assertFalse(licensing.verify(changed, self.pin))
        password = secrets.token_bytes(24).hex().encode()
        pem = self.key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                     serialization.BestAvailableEncryption(password))
        key = licensing.load_key(pem, password, self.pin, other)
        self.assertEqual(licensing.public_hex(key.public_key()), self.pin)
        for expected, updater in [(self.pin, self.pin), (other, self.pin)]:
            with self.assertRaises(ValueError):
                licensing.load_key(pem, password, expected, updater)
        with self.assertRaises(ValueError):
            licensing.issue(ec.generate_private_key(ec.SECP384R1()))


if __name__ == "__main__":
    unittest.main()
