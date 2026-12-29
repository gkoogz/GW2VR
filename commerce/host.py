"""Explicit live adapters only. The offline suite never constructs them."""
import getpass
import logging
import os
from pathlib import Path
import re
import smtplib
import ssl
import sys
import time

import stripe

from .ledger import Ledger
from .licensing import load_key
from .payments import Product
from .service import Webhook, Worker


def setting(name):
    value = os.environ.get("GW2VR_" + name)
    if not value:
        raise ValueError("Missing GW2VR_" + name)
    return value


def live_ledger():
    if os.environ.get("GW2VR_COMMERCE_MODE", "test") != "live":
        raise RuntimeError("Live commerce disabled")
    if os.environ.get("STRIPE_LOG") or stripe.log:
        raise ValueError("Disable provider request logging")
    logging.getLogger("stripe").disabled = True
    stripe.enable_telemetry = False
    product = Product(setting("PAYMENT_LINK"), setting("PRICE"), setting("PRODUCT"), live=True)
    pin = setting("LICENSE_PUBLIC")
    if not re.fullmatch("[0-9a-f]{128}", pin):
        raise ValueError("Missing license public key")
    return Ledger(setting("LEDGER"), product, pin)


def application():
    """WSGI factory. Needs neither a Stripe API key nor a private signing key."""
    return Webhook(live_ledger(), setting("STRIPE_WEBHOOK_SECRET"))


def fetcher(client):
    def retrieve(session):
        return client.v1.checkout.sessions.retrieve(session, params={
            "expand": ["line_items", "payment_intent.latest_charge"]
        }).to_dict()
    return retrieve


def make_worker():
    ledger = live_ledger()
    api_key = setting("STRIPE_RESTRICTED_KEY")
    if not re.fullmatch("rk_live_[A-Za-z0-9]+", api_key):
        raise ValueError("A restricted live Stripe key is required")
    client = stripe.StripeClient(api_key, max_network_retries=0, http_client=stripe.RequestsClient(timeout=(3, 8)))
    path = Path(setting("LICENSE_KEY_FILE"))
    if not path.is_absolute() or path.is_symlink() or not path.is_file() or path.stat().st_size > 16384:
        raise ValueError("Missing encrypted private key file")
    key = load_key(path.read_bytes(), setting("LICENSE_PASSWORD").encode("utf-8"),
                   ledger.public_key, setting("UPDATE_PUBLIC"))
    server = setting("SMTP_HOST")
    username, password = setting("SMTP_USER"), setting("SMTP_PASSWORD")
    context = ssl.create_default_context()

    def send(message):
        with smtplib.SMTP_SSL(server, 465, timeout=10, context=context) as smtp:
            smtp.login(username, password)
            if smtp.send_message(message):
                raise smtplib.SMTPException("Delivery refused")

    return Worker(ledger, key, fetcher(client), send, setting("FROM"))


def main():
    if sys.argv[1:] not in (["worker"], ["counts"], ["redeliver"]):
        print("No work requested. Use python -B -m unittest commerce.test_service for offline tests.")
        return 2
    try:
        if sys.argv[1] == "redeliver":
            ledger = live_ledger()
            operator = setting("OPERATOR")
            line = (getpass.getpass("Checkout ID and case nonce, separated by one space: ")
                    if sys.stdin.isatty() else sys.stdin.readline(320).removesuffix("\n"))
            session, request = line.split(" ")
            result = ledger.redeliver(session, request, operator, int(time.time()))
            print("Redelivery", result)
            return 0 if result == "queued" else 3
        if sys.argv[1] == "counts":
            ledger = live_ledger()
            for stage, reason, total in ledger.counts():
                print(stage, reason or "-", total)
            for stage, reason, total in ledger.redelivery_counts():
                print("redelivery", stage, reason or "-", total)
        else:
            worker = make_worker()
            for _ in range(32):
                if not worker.once():
                    break
        return 0
    except Exception:
        # Exceptions from providers can include credentials and response bodies.
        print("Commerce command failed. Check configuration and ledger health.", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
