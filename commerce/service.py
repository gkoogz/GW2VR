"""A WSGI inbox and a separate, bounded fulfillment worker."""
from email.message import EmailMessage
from email.utils import formatdate
import hashlib
import re
import sqlite3
import time

import stripe

from . import licensing
from .payments import Rejected, address, require


class Webhook:
    limit = 256 * 1024

    def __init__(self, ledger, secret):
        if not re.fullmatch("whsec_[0-9A-Za-z]+", secret):
            raise ValueError("Missing Stripe signing secret")
        self.ledger = ledger
        self.secret = secret

    def __call__(self, env, start_response):
        def reply(status):
            start_response(status, [("Cache-Control", "no-store")])
            return [b""]

        if env.get("PATH_INFO") != "/stripe/webhook":
            return reply("404 Not Found")
        if env.get("REQUEST_METHOD") != "POST":
            return reply("405 Method Not Allowed")
        media = env.get("CONTENT_TYPE", "").partition(";")[0].strip().lower()
        if media != "application/json" or env.get("HTTP_CONTENT_ENCODING", "identity") != "identity":
            return reply("415 Unsupported Media Type")
        length = env.get("CONTENT_LENGTH", "")
        if not re.fullmatch("[0-9]{1,9}", length or ""):
            return reply("411 Length Required")
        size = int(length)
        if size > self.limit:
            return reply("413 Payload Too Large")
        header = env.get("HTTP_STRIPE_SIGNATURE", "")
        try:
            if not size or not header or len(header) > 4096:
                return reply("400 Bad Request")
            raw = env["wsgi.input"].read(size)
            if len(raw) != size:
                return reply("400 Bad Request")
            # Verify the original bytes using Stripe's SDK. Keep its age
            # check and reject ambiguous or far-future timestamps as well.
            event = stripe.Webhook.construct_event(raw, header, self.secret, tolerance=300).to_dict()
            stamps = [part[2:] for part in header.split(",") if part.startswith("t=")]
            if len(stamps) != 1 or abs(int(time.time()) - int(stamps[0])) > 300:
                return reply("400 Bad Request")
        except (ValueError, stripe.StripeError, TypeError, KeyError, AttributeError, RecursionError):
            return reply("400 Bad Request")
        except OSError:
            return reply("503 Service Unavailable")
        try:
            self.ledger.product.receive(event, self.ledger)
        except Rejected:
            # Wrong product, unpaid, unrelated account or incompatible
            # event. A retry of this same authenticated snapshot cannot help.
            pass
        except sqlite3.Error:
            return reply("503 Service Unavailable")
        return reply("204 No Content")


def message(sender, recipient, attachment, redelivery=None):
    mail = EmailMessage()
    mail["To"] = address(recipient)
    mail["From"] = address(sender)
    mail["Subject"] = "Your GW2VR Pro Forever license"
    mail["Date"] = formatdate(localtime=False)
    # A deliberate resend gets a new Message-ID. Retries of that same
    # request keep it stable, without exposing an operator or case number.
    identity = attachment if redelivery is None else b"GW2VR-RESEND-1\0" + redelivery.encode("ascii") + attachment
    digest = hashlib.sha256(identity).hexdigest()
    mail["Message-ID"] = f"<{digest}@{sender.split('@')[1]}>"
    mail.set_content(
        "Thank you for supporting GW2VR. Save the attached file in a private place.\n\n"
        "Open GW2VR settings, choose Update / Pro Mode, then Activate from file. "
        "Select the attached .gw2vrlicense file. Keep a backup for future installations.\n"
    )
    mail.add_attachment(attachment, maintype="application", subtype="octet-stream",
                        filename="GW2VR-Pro-Forever.gw2vrlicense")
    return mail


class Worker:
    def __init__(self, ledger, key, retrieve, send, sender, clock=time.time):
        if licensing.public_hex(key.public_key()) != ledger.public_key:
            raise ValueError("License key mismatch")
        self.ledger = ledger
        self.key = key
        self.retrieve = retrieve
        self.send = send
        self.sender = address(sender)
        self.clock = clock

    def once(self):
        """Process one claim. All Stripe and SMTP calls are outside write transactions."""
        db = self.ledger
        job = db.claim(int(self.clock()))
        if job is None:
            return False
        try:
            session = self.retrieve(job["session"])
            recipient = db.product.recipient(session, job["session"], job["intent"])
            if job["stage"] == "check":
                if job["redelivery"]:
                    attachment = job["attachment"]
                else:
                    require(job["proof"] is None and job["attachment"] is None)
                    attachment = licensing.issue(self.key)
                    require(licensing.verify(attachment, db.public_key))
                db.prepare(job, recipient, attachment)
            else:
                # A retry must never change the file or its destination.
                require(job["recipient"] == recipient)
                if job["redelivery"]:
                    require(db.original(job, recipient))
                else:
                    require(job["proof"] is None and licensing.verify(job["attachment"], db.public_key))
                mail = message(self.sender, recipient, job["attachment"], job["redelivery"])
                if db.sending(job, int(self.clock())):
                    self.send(mail)
                    db.sent(job, int(self.clock()))
        except Rejected:
            db.fail(job, int(self.clock()), "validation")
        except (stripe.StripeError, OSError):
            db.fail(job, int(self.clock()), "provider", retry=True)
        return True
