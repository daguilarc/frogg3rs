## REMOVED Requirements

### Requirement: The Android app is Frogg3rs in Sheaf's runtime shell
**Reason**: Android no longer builds a native app from app/FroggersMain.cpp: it runs the browser build in Chrome (R5, R12).
**Migration**: See "Android runs the browser build in Chrome" below. The package name io.github.daguilarc.frogg3rs is no longer built; an installed APK keeps working until it is uninstalled.

### Requirement: Audio, MIDI and ring output keep running with the screen off
**Reason**: The foreground service and wake lock belonged to the native app.
**Migration**: See "Audio keeps running with the screen off" below, measured on the browser build. Twister ring answers with the screen off are not yet measured in Chrome.

### Requirement: A Twister on Android is offered its preset
**Reason**: The port names it records are JUCE's on Android; Chrome reports Web MIDI ports with its own names, not yet measured with a Twister attached.
**Migration**: The alias matching it relies on stays in Sheaf and its tests (`twister_preset_pairs_with_the_android_port_names`) stay in the tree; restate this once Chrome's names are measured.

### Requirement: The Android app lays out for a phone screen
**Reason**: The browser build's phone layout replaces it.
**Migration**: The web host's phone-width requirements and the `android` Playwright project cover the layout on an Android phone user agent.

### Requirement: The Android app asks for the microphone when an input is chosen
**Reason**: Chrome's own microphone prompt replaces the native permission request and the service's microphone type.
**Migration**: The web host's input requirements apply on Android unchanged.

### Requirement: Record on Android saves where the user chooses
**Reason**: The browser build saves a recording as a download, not through Android's save screen.
**Migration**: The web host's recording requirement applies on Android unchanged.

### Requirement: The Android app shows only the app surface
**Reason**: The manifest's full-screen display replaces the native window flags.
**Migration**: See "The site installs as an app and starts offline" in froggers-web-host.

### Requirement: The Android app is released as an APK signed with the registered key
**Reason**: There is no APK: .github/workflows/android-app.yml and the signing scripts are removed (task 0.5).
**Migration**: Phones install the site from Chrome; the frogg3rs_android release stays as it is and gets no new APK.

## ADDED Requirements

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
