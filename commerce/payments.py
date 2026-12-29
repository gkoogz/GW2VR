"""Strict checks for a single, fixed-price, Stripe-hosted Payment Link."""
from dataclasses import dataclass
import re

SKU = "gw2vr-pro-forever"
CENTS = 999
PAID = ("checkout.session.completed", "checkout.session.async_payment_succeeded")
HOLDS = ("charge.refunded", "charge.dispute.created")


class Rejected(ValueError):
    """A permanent mismatch. Never include a payload or email in an error."""


def require(ok):
    if not ok:
        raise Rejected()


def identifier(value, prefix):
    require(isinstance(value, str) and re.fullmatch(prefix + "[0-9A-Za-z]{1,220}", value))
    return value


def address(value):
    # One ordinary mailbox only. Route unusual addresses to manual review.
    require(isinstance(value, str) and len(value) <= 254 and value.isascii())
    name, _, domain = value.partition("@")
    require(re.fullmatch(r"[A-Za-z0-9_+%.!'-]{1,64}", name))
    require(not name.startswith(".") and not name.endswith(".") and ".." not in name)
    require("." in domain and all(re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?", part)
                                  for part in domain.split(".")))
    return value


def obj(item, kind):
    require(isinstance(item, dict) and item.get("object") == kind)


def amounts(item, **required):
    for field, expected in required.items():
        require(type(item.get(field)) is int and item[field] == expected)


def check_sku(item, *, required=False):
    metadata = item.get("metadata")
    if metadata is None and not required:
        return
    require(isinstance(metadata, dict) and metadata.get("sku", None if required else SKU) == SKU)


@dataclass(frozen=True)
class Product:
    link: str
    price: str
    product: str
    live: bool = False

    def __post_init__(self):
        identifier(self.link, "plink_")
        identifier(self.price, "price_")
        identifier(self.product, "prod_")
        require(type(self.live) is bool)

    def session(self, data):
        obj(data, "checkout.session")
        require(data.get("livemode") is self.live)
        session = identifier(data.get("id"), "cs_live_" if self.live else "cs_test_")
        require(data.get("payment_link") == self.link and data.get("mode") == "payment")
        require(data.get("ui_mode") in ("hosted_page", "hosted") and data.get("subscription") is None)
        require(data.get("status") == "complete" and data.get("payment_status") == "paid")
        require(data.get("currency") == "usd")
        amounts(data, amount_subtotal=CENTS, amount_total=CENTS)
        check_sku(data, required=True)
        return session

    def lines(self, lines):
        # An expanded page is sufficient only if it is also the last page.
        obj(lines, "list")
        items = lines.get("data")
        require(lines.get("has_more") is False and isinstance(items, list) and len(items) == 1)
        line = items[0]
        obj(line, "item")
        check_sku(line)
        amounts(line, quantity=1, amount_subtotal=CENTS, amount_total=CENTS, amount_discount=0, amount_tax=0)
        require(line.get("currency") == "usd")
        price = line.get("price")
        obj(price, "price")
        require(price.get("id") == self.price and price.get("product") == self.product)
        require(price.get("livemode") is self.live and price.get("currency") == "usd")
        require(price.get("type") == "one_time" and price.get("recurring") is None)
        require(price.get("billing_scheme") == "per_unit" and price.get("custom_unit_amount") is None)
        amounts(price, unit_amount=CENTS)
        check_sku(price)

    def receive(self, event, ledger):
        obj(event, "event")
        require(event.get("livemode") is self.live and not event.get("account") and not event.get("context"))
        event_id = identifier(event.get("id"), "evt_")
        kind = event.get("type")
        if kind not in PAID + HOLDS:
            return
        require(isinstance(event.get("data"), dict))
        data = event["data"].get("object")
        if kind in HOLDS:
            obj(data, "charge" if kind == "charge.refunded" else "dispute")
            require(data.get("livemode") is self.live)
            ledger.hold(identifier(data.get("payment_intent"), "pi_"))
            return
        session = self.session(data)
        if "line_items" in data:
            self.lines(data["line_items"])
        ledger.enqueue(event_id, session, identifier(data.get("payment_intent"), "pi_"))

    def recipient(self, data, session, intent):
        # Never rely on a redirect, an arbitrary metadata email or a client claim.
        require(self.session(data) == session)
        self.lines(data.get("line_items"))
        pi = data.get("payment_intent")
        obj(pi, "payment_intent")
        check_sku(pi)
        require(pi.get("id") == intent and pi.get("livemode") is self.live)
        require(pi.get("status") == "succeeded" and pi.get("currency") == "usd")
        amounts(pi, amount=CENTS, amount_received=CENTS)
        charge = pi.get("latest_charge")
        obj(charge, "charge")
        check_sku(charge)
        require(charge.get("payment_intent") == intent and charge.get("livemode") is self.live)
        require(charge.get("status") == "succeeded" and charge.get("paid") is True)
        require(charge.get("currency") == "usd" and charge.get("captured") is True)
        require(charge.get("disputed") is False and charge.get("refunded") is False)
        amounts(charge, amount=CENTS, amount_captured=CENTS, amount_refunded=0)
        details = data.get("customer_details")
        require(isinstance(details, dict))
        return address(details.get("email"))
