# Inline Image Previews

Planned for a future Fabulor release. This plan covers the first Windows client
implementation and the checks required before enabling it.

## User experience

- Offer **Preview image** in the transcript link menu for direct HTTPS links
  with a `.png`, `.jpg` or `.jpeg` path. A query string may be present, for
  example on a signed attachment link. Keep **Open Link** and copying in the
  same menu and make the preview action keyboard accessible.
- Start a request only when the user chooses **Preview image**. Indicate that
  loading contacts the image host. Show loading, cancellation and failure
  in the source conversation. Offer retry after a recoverable failure.
- Attach the preview beneath its source message with a **Hide preview**
  action. Size it to fit the transcript and retain the image's aspect ratio.
  Keep the reading position anchored when the preview appears or disappears.
  When the user is already at the bottom, keep the bottom in view.
- Store previews as display state attached to the source message. Text stays
  the basis for selection, copying, search, history and logging. Opening or
  hiding a preview does not create a chat event or change unread counts.

## Fetching and decoding

1. Validate the URL, request scope and selected route before starting network
   work. The first release supports publicly reachable HTTPS on port 443 with
   normal certificate and hostname validation. A configured or detected proxy
   makes the action unavailable until the preview fetcher can respect that
   route and enforce equivalent destination checks.
2. Resolve and validate addresses before connecting. Accept only globally
   routable addresses and connect to an approved result while retaining the
   original hostname for HTTPS. Verify the connected peer against that result.
   Handle redirects explicitly and repeat these checks for each destination.
   The first release permits at most two same-origin HTTPS redirects.
3. Fetch asynchronously using an isolated request context with fresh headers
   and no browser cookies, credentials or referrer. Accept successful responses
   whose content type and signature agree with a supported image format.
   Enforce the byte cap while streaming, even when the response declares a
   content length. Time out and cancel work that stops making progress.
4. Validate and decode remote images in an isolated Windows helper with
   bounded memory and no network access. Return only bounded pixel data and
   dimensions to the client. Prove isolation, resource limits, and cancellation
   on the supported Windows runtime before wiring the helper to the menu.

Start testing with a 4 MiB response cap, a 4,096-pixel limit on either image
dimension, and a 320 × 240 logical-pixel preview. Limit the app to two active
jobs and bound the decoded thumbnail cache to 16 MiB in memory. Cache entries
expire during the session and are discarded on exit. Tune the caps using
measured resource use before release.

## Transcript integration

Bind each request to the source conversation and message using stable
identifiers. Cancel or discard results when that conversation closes, its
message is cleared or evicted, or the user hides the preview. Cancel all jobs
on shutdown. Apply completed thumbnails on the GTK main thread.

Have the transcript reserve space for a visual attachment after its text
entry. Integrate that space with line lookup, hit testing and scrollbar
range calculations. Test scroll and selection anchors before connecting the
renderer to live requests. Use an accessible label and keyboard action for
preview controls and report their state in the client accessibility tree.

## Implementation and acceptance

1. Prototype transcript attachments using local fixture images. Verify
   forward and reverse selection, timestamps, wrapped messages, Find,
   viewport anchoring, and copying across an attachment. Check DPI changes,
   detached windows and theme changes on Windows.
2. Build and test the bounded fetcher and decoder independently. Cover URL
   validation, redirects, private addresses, DNS changes, response and pixel
   limits, truncated and mismatched files, broken certificates, cancellation
   and worker failure. Use controlled test transport and image fixtures.
3. Connect the menu action to the pipeline. Test rapid clicks, duplicate
   URLs, cache eviction, tab switching, transcript clearing, profile restart,
   and shutdown. Verify that merely receiving, scrolling past or restoring a
   message never makes a network request.
4. Verify the Windows candidate in both Installed and Portable mode. Confirm
   that the preview appears in its original conversation, the existing link
   actions work, and ordinary chat remains responsive under load. Document
   supported formats, click-to-load behaviour and network privacy before
   release. Evaluate automatic previews as a separate future decision.
