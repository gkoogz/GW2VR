# Update / Pro Mode

The [settings panel](../src/VrMenu.cpp) is a local preview. VR stays free with unlimited play. The proposed **Pro Forever** option covers Alt+Tab multitasking in VR for a one-time **$9.99**. The price and terms need owner review before sale. No purchase is available in the preview. The panel leaves desktop windows, hotkeys, headset use and every existing preference alone.

## What a player sees

The GW2VR wordmark sits at the top left of Settings. A gold **PRO FOREVER** tag follows it when the host reports a verified Pro Forever license. The quick menu, icon tooltip and shortcut menu show the same status. You can still drag the window by the logo. Preview access to desktop windows and an existing multitasking entitlement do not display a lifetime license badge.

* In a preview build, the last tab explains that multitasking is included. If a local verifier is connected, **Activate from file...** requests a file picker for the signed `.gw2vrlicense` attachment. The panel never asks for an account, email address or pasted key.
* A verified owner sees **Pro Forever is active**. An unreadable key suppresses sales prompts until the player can check their copy.
* An unsigned, invalid or unreadable file produces a short explanation. A failed replacement must preserve any previously verified access. Closing the picker changes nothing.
* **Check for updates** and **Install when I exit GW2** are separate requests. An update check cannot authorize installation. Without a provider, the preview explains the [manual setup process](Install.md#update-repair-or-remove).

## What is wired up

The standalone [host](../src/Addon.cpp) sends the [menu](../src/VrMenu.cpp) a status snapshot and checks each request against the current state. The [service](../src/distribution/Service.cpp) runs file access, update transfers, license selection and browser launch on a worker. The default build starts no sales or update worker. Changing a local preference cannot enable sales. A preview with only a release public key can check for updates. Nothing checks for updates at startup.

| CMake input | Purpose |
| --- | --- |
| `GW2VR_UPDATE_PIN` | Public P-256 point for the release signer. Empty leaves manual setup available. |
| `GW2VR_LICENSE_PIN` | A different public P-256 point for the [license issuer](../commerce/README.md). Empty disables activation. |
| `GW2VR_CHECKOUT` | An approved HTTPS Stripe Payment Link. Opening it requires an explicit request. |
| `GW2VR_COMMERCIAL_APPROVED` | Off by default. Turning sales on requires approval, a valid checkout link and both public keys. |

The two public points use 128 lowercase hexadecimal characters each, X followed by Y. Keep the private keys separate and outside the game and source tree. See the [order service](../commerce/README.md) and [update packager](../commerce/updates/README.md) for the operator setup and limitations. These components require separate hosting and release operations.

## Free and Pro access

Only the VR desktop window feature and its shortcuts use the entitlement. The operating system's Alt+Tab shortcut and the player's saved preferences remain intact. The game never receives a payment credential. The order service associates the checkout email with a signed bearer file. Reopening that file activates another installation offline. Anyone with a copy can use it. Refund enforcement, device limits and an online revocation service are outside this design.

With sales enabled, an unknown, invalid or inaccessible license cannot unlock desktop panes or trigger a purchase reminder. The local verifier checks a signed file before saving it under `%LOCALAPPDATA%\GW2VR\Pro.gw2vrlicense`. After a valid activation, the host refreshes pane access without making the player restart VR. The client has no customer lookup and emits no email or license content into the panel. An existing-owner state is modeled for future migration. No migration is currently configured.

The [play clock](../src/ProMode.h) saves one elapsed time in `PlayTime.bin` about once a minute and on a clean exit. Only active, focused gameplay with current world data, an awake headset and the commercial free offering counts. The counter excludes character selection, maps, loading, demo mode and gaps over one second. Combat counts toward ten hours. The dismissible card waits until the player is clear of combat, competitive play, keyboard entry, settings and existing mouse drags. It disappears after 15 seconds or on interruption. It does not pause the game. **Details** opens the tab. Ignoring the card cannot create a backlog.

## Updates on exit

1. **Check for updates** requests the public GitHub release manifest. The [verifier](../src/distribution/Manifest.cpp) checks its signature and compares four numeric version components before offering a newer version.
2. **Install when I exit GW2** is one action. [Delivery](../src/distribution/Delivery.cpp) selects a patch for the exact saved installer when possible. An absent or unavailable patch can fall back to the full installer. A verification failure blocks installation. The reconstructed installer must match the signed size and SHA-256.
3. Setup opens from verified local storage. It checks the selected folder and existing permissions before acknowledging the game process. A private handshake distinguishes a running helper from a successful process launch. An unconfirmed launch switches the panel to manual instructions.
4. Setup waits for the actual game to close. It rechecks the folder, executable and other running instances, then uses the ordinary [installer transaction](Install.md#update-repair-or-remove). It does not close GW2 or request elevation. A player who needs administrator access must use the manual installer. A scheduled update is still pending. Confirm the installed version after reopening.

## Verification and launch requirements

`ProModeTests` and `ProMenuTests` cover eligibility, timer boundaries, tab layout and reminder interactions. `ServiceTests` covers worker lifetime and stale requests. `LicenseStoreTests`, `ManifestTests` and `DeliveryTests` exercise offline signatures, exact reconstruction, staging and refusal paths. `Delivery-handoff` starts two private stand-ins to verify that updates wait for game exit. The installer suite checks cancellation, rollback, other game folders and a competing launch.

`HttpTransfer` uses a loopback server to verify shutdown while a peer stays silent, leaves response headers unfinished or holds the body open. The worker initiates [asynchronous WinHTTP cancellation](https://learn.microsoft.com/en-us/windows/win32/winhttp/concurrency-in-winhttp) by closing its own request. The session's [unload notification](https://learn.microsoft.com/en-us/windows/win32/winhttp/option-flags#winhttp_option_unload_notify_event) keeps the callback state and read buffer alive until WinHTTP has finished. The HTTPS destination, redirect checks, transfer size limits and signed update verification remain in the production path.

The preview ships with sales off. Before accepting payment, review the [ArenaNet Content Terms](https://www.arena.net/en/legal/content-terms-of-use) and [third-party policy](https://help.guildwars2.com/hc/en-us/articles/360013625034-Policy-Third-Party-Programs), establish permission for this particular add-on, review licensing of bundled components and confirm pricing, support, privacy, refund and lifetime terms. Complete an actual test-mode checkout, email delivery and license activation. Independently review and sign the release artifacts, rehearse a hosted update on test installations and verify recovery. Local fixtures cannot establish these outcomes.
