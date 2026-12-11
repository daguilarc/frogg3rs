# froggers-android-host Specification

## Purpose
TBD - created by archiving change frogg3rs-android-app. Update Purpose after archive.
## Requirements
### Requirement: Android runs the browser build in Chrome
On Android, Frogg3rs SHALL be the published browser build running in Chrome,
installable from the site (froggers-web-host), cross-origin isolated by its
service worker, and SHALL start offline after one online visit.

#### Scenario: The app boots isolated in Chrome on Android
- **WHEN** the site is opened in Chrome on an Android 15 system image, served with no isolation headers
- **THEN** the page becomes cross-origin isolated and the app boots with no boot error
- Check: `app/browser/e2e/android-device.spec.mjs`, `the app boots cross-origin isolated in Chrome`.

#### Scenario: The app boots with the site unreachable
- **WHEN** the app has loaded once and the site then cannot be reached
- **THEN** a reload boots the app isolated with no boot error
- Check: `app/browser/e2e/android-device.spec.mjs`, `after one online visit, the app boots with the site unreachable`.

### Requirement: Audio keeps running with the screen off
While the app plays in Chrome on Android, its audio output SHALL keep advancing
with the screen off and the device forced idle.

#### Scenario: Two minutes screen off and forced idle
- **WHEN** the app is playing and the screen is turned off and the device forced idle for two minutes
- **THEN** the audio system writes at least 99% of the frames real time calls for at 48 kHz
- Check: `app/browser/e2e/android-device.spec.mjs`, `audio keeps advancing through two minutes screen-off and forced idle`.

