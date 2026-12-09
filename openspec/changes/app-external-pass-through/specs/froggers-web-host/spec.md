## MODIFIED Requirements

### Requirement: Site links carry the legacy roles under new references
THE published site SHALL present the same operator-facing link roles the
legacy site presents (desktop downloads, license, manual), each pointing
at the current product's equivalent: URLs minted under the renamed
origin, release links referencing the release being published, and the
manual link pointing at the manual that documents the published app. The
download role SHALL follow the visitor's device: on an Android phone it SHALL
read "Install Android app" and point at the manual's steps for installing this
site as an app from Chrome, and on an iPhone it SHALL be absent, because neither
the desktop app nor the Android app runs there. Desktops and iPads SHALL keep the desktop download.

<!-- RESTATES-EXCEPT
the download link reads "Download Android app"
  keeps: the plugin, license and manual links are unchanged
-->

#### Scenario: Link roles preserved, references renewed
- **WHEN** the published site, opened on a desktop computer, is compared to the legacy site
- **THEN** every legacy link role is present and resolves
- **THEN** no link target carries the old repository name
- Check: `app/browser/e2e/link-roles.spec.mjs`, `every non-download link role is present exactly once` and `the download role resolves per project`.

#### Scenario: An Android phone is offered the Android app
- **WHEN** the site loads with an Android phone's user agent
- **THEN** the download link reads "Install Android app" and points at https://github.com/daguilarc/frogg3rs/blob/main/MANUAL.md#installing-the-android-app
- **AND** the plugin, license and manual links are unchanged
- Check: `app/browser/e2e/download-link.spec.mjs`, `resolves for this project's device class` and `the separator after the download link is removed together with it`.

#### Scenario: An iPhone is offered no app download
- **WHEN** the site loads with an iPhone's user agent
- **THEN** no download-app link is present
- **AND** the plugin, license and manual links are unchanged
- Check: `app/browser/e2e/download-link.spec.mjs`, `resolves for this project's device class` and `the separator after the download link is removed together with it`.

## ADDED Requirements

### Requirement: The site installs as an app and starts offline
THE published site SHALL carry a web app manifest (name, start URL, full-screen
display, 192 and 512 px icons) so Chrome offers to install it, and its service
worker SHALL keep a copy of every same-origin file it serves, answering from the
network first and from the copy when the network fails, so that after one online
visit the app starts, cross-origin isolated, with no connection (R12).

#### Scenario: The app starts offline after one online visit
- **WHEN** the site has loaded once online from a host that sends no isolation headers, and the network is then cut
- **THEN** a reload boots the app cross-origin isolated with no boot error
- Check: `app/browser/e2e/offline.spec.mjs`, `after one online visit, the app boots with the network offline`.
