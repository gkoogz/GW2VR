# Pro Forever fulfillment

This private Python service accepts a GW2VR Pro Forever checkout for **USD 9.99** and prepares a signed license attachment. The proposed one-time purchase includes Alt+Tab multitasking and every current and future GW2VR feature, with no subscription or license expiry. VR remains free with unlimited play. The service has no connection to the game and no checkout, public download, activation or lookup endpoint.

**Current state** — local tests only. No listener starts on import. Live adapters refuse to initialize unless the operator explicitly enables them and provides the required configuration. No account, product, payment page, email account or release key is supplied. Owner review, platform approval, a tested activation path and a real delivery and support process are still needed before any sale.

## Run the isolated tests

Use Python 3.10 or newer with the two packages in [requirements.txt](requirements.txt). In the repository root, run

```text
python -B -m unittest commerce.test_service -v
```

Tests generate ephemeral keys and synthetic, signed webhook bodies. Stripe's real Python SDK verifies the signatures. The tests prohibit network connections, DNS, live clients and real SMTP. Every ledger uses a fresh temporary directory. No credentials are required. There is deliberately no unsigned webhook shortcut.

## Payment checks

The payment page is a Stripe-hosted Payment Link with exactly one fixed, one-time Price and quantity one. Its metadata must include `sku=gw2vr-pro-forever`. Stripe [copies Payment Link metadata](https://docs.stripe.com/metadata) to the Checkout Session. The merchant must provision the link, product and price separately.

1. The [WSGI endpoint](service.py) accepts only `POST /stripe/webhook` with the raw JSON body, a content length up to 256 KiB and a Stripe signature. Use direct-account [snapshot webhooks](https://docs.stripe.com/webhooks?lang=python) over HTTPS. Keep the server clock synchronized. The signature window is five minutes. Configure the reverse proxy to bound request sizes and omit request bodies, headers and query strings from logs.
2. Subscribe to `checkout.session.completed`, `checkout.session.async_payment_succeeded`, `charge.refunded` and `charge.dispute.created`. Unpaid completions wait for the [delayed success event](https://docs.stripe.com/checkout/fulfillment?ui=full-page). Unrelated, incompatible or unpaid signed snapshots are acknowledged without fulfillment. Malformed or unauthenticated requests receive an error. A database failure returns 503 so the provider can retry.
3. [The worker](host.py) retrieves the [Checkout Session](https://docs.stripe.com/api/checkout/sessions/retrieve?lang=python) with expanded `line_items` and `payment_intent.latest_charge`. It validates the exact link, product, price, payment intent, SKU, quantity, currency, amount, successful capture and absence of refunds or disputes. It refuses incomplete or paginated [item lists](https://docs.stripe.com/api/checkout/sessions/line_items?lang=python), mismatched metadata, discounts, added tax, subscriptions and multi-item orders. An unexpected result moves an accepted order to manual review. Confirm the merchant's price, geography and tax requirements before offering this narrow checkout.
4. The worker deposits the exact signed bytes and destination together in SQLite. A subsequent claim checks the current checkout again, including the recipient and charge, then sends an email over authenticated TLS. Only `customer_details.email` from the retrieved paid checkout is accepted. That field is a delivery address. It does not establish legal identity or prove control of the mailbox. The service never accepts an email from a redirect, game client or metadata field.

## License wire format

[licensing.py](licensing.py) uses [P-256 ECDSA with SHA-256](https://cryptography.io/en/latest/hazmat/primitives/asymmetric/ec/). The attachment `GW2VR-Pro-Forever.gw2vrlicense` is exactly 174 ASCII bytes, without a byte order mark. Each of these lines ends in one LF.

| Line | Contents |
| --- | --- |
| 1 | `GW2VR-PRO-1` |
| 2 | 32 lowercase hexadecimal characters from 16 random bytes |
| 3 | 128 lowercase hexadecimal characters representing the 32-byte big-endian r and 32-byte big-endian s, in that order |

Sign the first two lines including both LF characters. Convert the library's DER signature to the fixed-width representation. The Windows public key is the 32-byte big-endian x coordinate followed by the 32-byte big-endian y coordinate, encoded together as 128 lowercase hex characters. `licensing.public_hex` produces this value. Provision an encrypted P-256 key outside the repository. Confirm its public key matches the client and differs from the update signing key.

The file contains no purchaser email, transaction ID, machine ID or expiry. An offline bearer license can be copied. A refund or dispute can stop pending fulfillment but cannot revoke a delivered copy. A reversal racing an SMTP submission may arrive too late to stop it. Operators must reconcile such cases and agree on a refund and replacement policy before launch.

## Configuration for a future operator

The default mode is `test`. The [live factories](host.py) require `GW2VR_COMMERCE_MODE=live`. Never place credentials in the game, repository, test fixtures or command line. Supply secrets separately to the minimum necessary process. Use an isolated service account, a private directory on a local filesystem, restricted file permissions, encrypted storage and protected backups. The installed Windows client only needs the public key.

| Process | Required environment variables beginning with `GW2VR_` |
| --- | --- |
| All live commands and the WSGI factory | `COMMERCE_MODE`, `LEDGER` (absolute SQLite path), `PAYMENT_LINK` (plink ID), `PRODUCT` (prod ID), `PRICE` (price ID), `LICENSE_PUBLIC` (client pin) |
| WSGI factory `commerce.host.application()` | `STRIPE_WEBHOOK_SECRET` for the registered endpoint |
| Worker | `STRIPE_RESTRICTED_KEY` with read access to the required Stripe objects, `LICENSE_KEY_FILE` (absolute encrypted PEM path), `LICENSE_PASSWORD`, `UPDATE_PUBLIC` (distinct P-256 pin), `FROM`, `SMTP_HOST`, `SMTP_USER`, `SMTP_PASSWORD` |
| Private redelivery command | `OPERATOR`, a per-operator alias of 1–32 ASCII letters, digits, underscores or hyphens |

The live worker entry point is `python -B -m commerce.host worker`. It processes at most 32 steps per invocation. A scheduler must invoke it periodically. SMTP uses port 465 with certificate verification. There is no built-in public server. Keep production debug output and request logging disabled.

## Delivery and recovery

The [ledger](ledger.py) binds each database to the payment mode, product identifiers and signing pin. Event, session and payment intent identifiers are unique. Replaying an event or a second success notification for the same checkout cannot create another order. The worker claims a step for two minutes and releases the database lock before any provider call. A crashed worker's lease expires. A stale worker cannot overwrite a newer claim.

Mail delivery is **at least once**. If SMTP accepts a message just before a crash, a retry may deliver another copy with the same attachment and Message-ID. Success means the SMTP relay accepted the message. It cannot confirm inbox delivery. Provider failures back off from one minute to one hour. Eight failures in either stage trigger manual review.

`python -B -m commerce.host counts` reports aggregate states and reason codes only. Review held and failed orders against Stripe and mail-provider records under restricted access. The service has no automatic customer-facing resend or dispute-clear route. Do not delete deduplication records to force a retry. Preserve the original signed file. Any signing-key or product migration requires deliberate handling of the old ledger and existing client pins.

No raw webhook bodies, license passwords or card data enter the ledger. The recipient is kept server-side while mail is pending, then cleared from the active row after acceptance, review or a hold. On first acceptance the ledger keeps a SHA-256 fingerprint of the Checkout Session ID, payment intent ID, exact mailbox and exact attachment. The fingerprint can be used to check a guessed address. Treat the fingerprint, checkout IDs, signed bytes and operator audit as sensitive. Establish retention and deletion rules for the database, backups, email delivery and support records before launch.

## Resend an existing license

This is a private operator action. Restrict access through the operating system and record authenticated operator access separately. The alias identifies the case handler for audit purposes. Anyone with unrestricted write access to the SQLite database could alter the audit. The command requires no Stripe, mail or signing credentials.

Before upgrading, pause the old worker and back up the ledger. Upgrade all processes together. Opening the ledger adds the receipt and audit tables. Previously completed orders without a receipt are **ineligible**. A current Stripe address alone cannot establish the original delivery address. Never backfill those records from a fresh lookup.

1. Locate the original successful checkout in the restricted merchant records. Check the support case and delivery status first. Never accept an alternate destination. A lost mailbox, a changed address or a disputed order requires owner review.
2. For one authorized resend, generate a private case nonce with `python -B -c "import secrets; print(secrets.token_hex(16))"`. Keep it with the support case and reuse it if the command's outcome is uncertain.
3. Set `GW2VR_OPERATOR` for the case handler. Run `python -B -m commerce.host redeliver` from the repository root on the protected host. Enter the Checkout Session ID, one space and the 32 lowercase hexadecimal nonce at the hidden prompt or via protected standard input. Keep these values out of shell arguments and logs. The command accepts no email address.
4. A `queued` response (exit 0) records a request. The scheduled worker retrieves the paid checkout again before preparing mail and before every SMTP attempt. It repeats all product, payment and reversal checks, verifies the stored signature and checks the original receipt, including exact email spelling. It only sends the original attachment to the original address. Each deliberate resend gets a new Message-ID that stays fixed across retries.

Only one request can be pending for a checkout. Allow 15 minutes after the last relay acceptance and at most three accepted redeliveries per checkout in a rolling 24 hours. Reusing a nonce returns `duplicate` even after restart. The first outcome remains recorded. `limited` and `ineligible` also leave the order untouched. These three results return exit 3. A configuration, input or database error returns exit 1. Incorrect usage returns exit 2.

Check `counts` for aggregate progress. The restricted `redeliveries` table records the case nonce, operator alias, matching session if known, request and completion times, status, reason and count of submissions authorized by the worker. A submission may fail before reaching the relay. A mismatch or exhausted retries ends in `review`. A reversal event moves a queued request to `held`. Never bypass a hold or issue a different key to complete a resend.

## Check unexpected activation results

Ask the buyer to keep the attachment private and save it unchanged to a local folder. In **Update / Pro Mode**, choose **Activate from file**. The client verifies and saves the file offline. Neither SMTP acceptance nor the service ledger can confirm activation. Cancelling the picker leaves prior access unchanged. A failed import cannot replace a verified license. Do not ask the buyer to repurchase or post the file publicly.

| Client result | Support check |
| --- | --- |
| Pro Forever is active | Activation succeeded. Keep a private backup for future installations. |
| Unsigned or could not be verified | Save the original attachment again without opening it in a text editor. Check the 174-byte format and confirm the released client trusts the issuing public key. A resend cannot fix a mismatched client key. |
| Could not read the selected file | Use a downloaded, readable local file with the original extension. Avoid links, cloud placeholders and locked files. |
| Activation unavailable or no activation button | Check the build's license support and issuer pin, the file picker and write access to the user's local GW2VR folder. Preview builds include multitasking and disable purchases. |
