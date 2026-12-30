# Packager

Packager builds themed Windows, macOS and Linux installers from a single `installer.cfg`. The project includes the `packager` CLI and installer templates. On Windows, the installer and uninstaller template EXEs are embedded in the CLI. On macOS, the CLI uses a separate installer app template.

## Package with Reflex

The `package` task generates and builds the Release product, then uses the existing packager to create the installer. Windows produces a setup EXE and ZIP. macOS signs the setup app and puts it in a signed DMG. The task opens the folder containing the finished package. [tasks.cfg](tasks.cfg)

Install Visual Studio C++ build tools on Windows or Xcode on macOS. On macOS, install your Developer ID Application signing identity in Keychain before packaging.

### Configure signing and notarization on macOS

Save this JSON in a private text file outside the checkout. Use the signing identity name shown by `security find-identity -v -p codesigning` and an Apple app-specific password.

```json
{
  "signing_identity": "Developer ID Application: Company Name (TEAMID)",
  "notarization": {
    "apple_id": "you@example.com",
    "team_id": "TEAMID",
    "app_specific_password": "xxxx-xxxx-xxxx-xxxx"
  }
}
```

Store the file as one Reflex secret. You can delete the text file after storage succeeds. Run `reflex import` from the packager checkout to register the tasks.

```sh
reflex import
reflex set-secret MACOS_SIGNING_CREDENTIALS --path "$HOME/macos-signing.json" &&
  rm -- "$HOME/macos-signing.json"
```

`reflex package .` uses the identity for the product's Release signing configuration and manually signs the setup app and DMG. Run `reflex notarize .` from the same product folder to submit the DMG, wait for acceptance, and staple and validate the ticket. The task passes the app-specific password to `notarytool` at runtime. [Apple notarization workflow](https://developer.apple.com/documentation/security/customizing-the-notarization-workflow)

Without `MACOS_SIGNING_CREDENTIALS`, packaging uses `INSTALLER_SIGN_IDENTITY`. Notarization uses the `INSTALLER_NOTARY_CREDENTIALS` API key secret or the existing `notarytool` Keychain profile named by `INSTALLER_NOTARY_PROFILE`.

### Try the example

From the directory containing the checkout, import `tasks.cfg`, build the packager, and package the example.

```text
cd packager
reflex import
reflex build-packager
cd example
reflex package .
```

The task builds and packages `PackagerExample`, a default Reflex++ C++ app. Look in `example/output/` for `ExampleSetup.exe` and `ExampleSetup.zip` on Windows or `Example Setup.dmg` on macOS.

Run `reflex build-packager` again when you update the packager.

### Package your own app

Put `installer.cfg` beside your product's `project.cfg`. Packager reads the same file on both platforms and uses the `windows` or `macos` section for the current build. Use the example as a starting point for defining your payload, license, theme, and install destinations. [example/installer.cfg](example/installer.cfg)

Run `reflex package .` from the product folder, or register its path once and build from any terminal directory. Quote the variable reference so Reflex expands it.

```text
reflex set MY_APP "/path/to/myapp"
reflex package '$(MY_APP)'
```

The task uses the output folder and filename from `installer.cfg`. The ZIP or DMG uses the installer's filename with the archive extension.

## Use packager directly

For an already-built product, build the Release packager and run it with the path to `installer.cfg`. These commands run from the packager checkout and use the example's built payload.

**Windows**

```powershell
reflex generate windows
reflex build windows Release --target packager
.\output\windows\Release\x64\packager.exe build example/installer.cfg
```

**macOS**

```sh
reflex generate macos
reflex build macos Release --target packager
./output/macos/Release/packager/packager build example/installer.cfg \
    --template output/macos/Release/installer_template/installer_template.app
```

You can also spell out the CLI command as `packager build --path installer.cfg`. Pass `--output-folder <folder>` to change where the installer is written. Relative cfg paths start at the directory containing `installer.cfg`. Relative command-line paths start at the working directory. On macOS, choose a folder where the setup app does not already exist.

Use `packager get-output-path path/to/installer.cfg` to print the resolved path without building the installer. It accepts the same `--output-folder` override.

The macOS example release script takes a Developer ID Application identity and a `notarytool` profile to sign, notarize, and staple the example DMG. [example/release-installer.sh](example/release-installer.sh)

## Installer configuration

- Set `product`, `vendor`, `version`, a unique `app_id`, and `license` pointing to UTF-8 text. Keep the app ID and component IDs stable across releases.
- Use unquoted, case-sensitive `Key32` identifiers for locations, components and custom actions, such as `id: Core;`. The optional `desc` overrides the displayed ID. Keep `app_id` as a quoted string.
- Set `output_folder` and `output_filename` in each platform section as needed. The defaults are `output/` beside `installer.cfg` and the product name. Packager always sets the filename extension to `.exe` or `.app` for the current platform. A legacy `output` field supplies both values when the two new fields are omitted.
- Declare `locations`, `components`, and `files` in each platform section you build. Set `editable: true` on a location to show it on the wizard's **Customise** page. The optional `desc` supplies its label, which defaults to the location ID.
- Use `$(Product)`, `$(Vendor)`, and configured location IDs in paths. Both platforms provide `$(ProgramFiles)` and `$(AppData)`. On Windows, `$(AppData)` resolves to machine-wide ProgramData. On macOS, the built-ins resolve to `/Applications` and `/Library/Application Support`, and `$(AudioPlugIns)` resolves to `/Library/Audio/Plug-Ins`.
- Give a component `details` to explain it below its name, and `group` to list it under a title. Components with the same group must follow each other.
- `welcome` replaces the text of the first page and `components_text` the line above the component list. Both can be set for all platforms or inside one. Write `\n` for a line break.
- Each file entry has `src` and a destination directory `dest`. A file's `component` matches a component ID. Files without a component are always installed. Set `optional: true` on a component to make it selectable. Its optional `desc` supplies the checkbox label, which defaults to the component ID.

### Custom actions

Add a `custom` array inside each platform section. See [example/installer.cfg](example/installer.cfg) and its [scripts](example/scripts/) for Windows shortcuts and the **Launch Standalone** option on both platforms.

- Give each action a unique, stable `id` and an `install` path relative to the cfg. Packager embeds the UTF-8 script. Windows runs Windows PowerShell and macOS runs `/bin/sh`.
- Each action shows a checkbox on **Ready to Install** unless you set `automatic: true`. Setup restores the last saved selection. With no saved choice the box starts unchecked unless you set `default: true`.
- Use `components: [VST2, VST3];` to show and run the action if either component is selected. The action runs once even when both match. Omit the filter to apply it to every installation. Files still use a single `component: Core;`.
- Windows actions run in the elevated worker by default. Set `elevated: false` to run a script in the process that started setup or uninstall. Start setup normally to launch applications as the signed-in user. If you explicitly run setup as administrator, the original process already has administrative privileges. macOS actions run as the current user by default. Set `elevated: true` to run one as root. Elevated actions run before user actions, so that setup asks for the password once.
- Setup runs selected actions in order after installing files and, on Windows, registering the uninstaller. It waits for each script to exit. A nonzero exit stops the remaining actions and leaves installed files in place. Put launch actions last and start the app without waiting for it to close.
- Supply `uninstall` to embed a cleanup script. After each successful action, setup records its cleanup script, privilege setting and installer variables in the receipt. Running the same action again with cleanup replaces its previous record. Uninstall runs cleanup in reverse order before removing files. Scripts should tolerate repeat runs.

Scripts receive `INSTALL_PRODUCT`, `INSTALL_VENDOR`, `INSTALL_VERSION` and `INSTALL_APP_ID`. Each configured location supplies `INSTALL_LOCATION_<id>` with its resolved path, including user edits. Each component supplies `INSTALL_COMPONENT_<id>` with `1` or `0`. Use identifiers that work as shell variable names. The example reads `$env:INSTALL_LOCATION_ExampleLocation` in PowerShell and `$INSTALL_LOCATION_ExampleLocation` in sh.

### Cleanup, shared files and checks

- `remove: ["$(CLAP)/Old Name.clap"];` in a platform section deletes exact paths before copying. Paths can use locations. Wildcards and top-level folders are refused.
- `remove_previous: true;` deletes everything the last version installed, so a component left unticked goes away. On Windows, setup looks for files in use before it deletes anything. On Linux and macOS it unpacks the new version first.
- `keep: true;` on a file leaves it in place on uninstall. Use it for files shared with other products.
- `newer_only: true;` on a file (Windows and macOS) skips it when the installed copy has a higher version. macOS compares `CFBundleVersion`.
- `detect` on a location is a script that prints its default folder. Printing nothing keeps `path`. Exit code 1 means the folder does not exist on this machine, and components that need it are shown as not found.
- `if_missing: "The plug-in only.";` on a location with `detect` keeps those components available. Setup leaves out the files that go there and shows this text in place of the component's `details`.
- `check` on a location is a script that prints a warning about the chosen folder. The text appears on **Ready to Install**.
- `required: false;` on a custom action lets setup finish when the action fails, and shows its output on the last page. On Windows, exit code 3010 asks for a restart.
- `default: false;` on an optional component leaves it unticked the first time.
- `replaces_inno: "AppId";` (Windows) removes the entry and uninstaller of an Inno Setup installer with that AppId.

`detect` and `check` run as the person installing, before any request for administrator rights.

### Install without the wizard

```text
Setup.exe --silent [--components "A,B"] [--actions "C,D"|none] [--log C:/path/log.txt]
```

Without `--components`, setup installs the defaults. The exit code is 0 when installed, 3010 when a restart is needed and 1 on failure. On Linux and macOS the uninstaller also accepts `--silent` and `--log`, and exits with 1 when it leaves something behind. On macOS, run the executable inside the setup app. It needs `sudo` when it installs outside the home folder, and fails without changing anything otherwise.

### Offer a newer installer

The wizard can look for a newer version of itself and offer it on the first page. Packager has no idea where a product publishes its releases, so the product's build supplies that part: a source file that implements [`Installer::Updater`](code/installer/updater.h), built in with

```text
reflex generate linux --variables 'UPDATER_SOURCE: "code/installer/updater_product.cpp";'
```

The offer uses the `Notes` style of the `Welcome` page, with a `Notice` for the text and an `UpdateButton`.

### Theme

Set `theme_path` to a directory containing `styles.glx` at its root. The packager embeds the directory and preserves its subfolders. Reference assets with the `:res:Installer/` prefix, such as `:res:Installer/logo.svg`. The [example stylesheet](example/theme/styles.glx) shows the wizard's style IDs, including `header`, `body`, `footer`, and the page aliases. The component list uses `GroupTitle`, `Separator` and `DetailedCheckBox`, and `footer` has a `status` text for the version and the installed size.

To edit from disk in the Reflex IDE, build the Debug `installer_template` and pass these arguments from the installer project directory.

```text
--theme-path example/theme
```

The Debug template uses simulated installer data and previews the Retry page. Package the example cfg to see the actual component list and destinations.

## Platform behavior

### Windows

The packager embeds the installer and uninstaller templates, then writes the payload, theme, license, and optional icon into the final EXE as PE resources. Payload blocks use Windows LZMS compression. Sign the final EXE after packaging if distributing a signed installer.

`Uninstall.exe` goes inside the setup EXE, so sign it first. Building the packager leaves `uninstaller_template.exe` beside `packager.exe`. Sign a copy of it and pass that to `packager build` with `--uninstaller <file>`. Without the option, the uninstaller is unsigned and Windows shows its publisher as unknown.

A trailing slash on `src` includes a tree. Use `exclude_types` for bare file extensions and `exclude` for paths relative to the source tree. Use `solid_group` to group files for compression. Migrate `start_menu: true` to the example's separate Start Menu and desktop actions and adapt their target paths to your application.

The wizard starts with the caller's privileges. When installation begins it requests administrator approval for a second instance of the same EXE. This worker reads its own embedded package, installs files, registers the uninstaller and runs elevated actions. A local named pipe carries choices, progress, script requests and results. The original process runs user actions in sequence and saves preferences on success.

Setup replaces files in place and offers Retry when Windows reports a file lock. The same worker resumes at the locked file. A file whose installed copy is already identical is left alone, so a shared library (`keep: true`) in use does not stop setup. A failed install can leave files already copied. Uninstall uses the same elevation mechanism, reads the receipt to remove recorded files and shortcuts, then schedules cleanup of the running uninstaller for the next restart. An elevated shell can run `Uninstall.exe --silent` to suppress result dialogs while keeping diagnostics and the exit code.

### macOS

The template and packager build for Intel and Apple silicon. The installer targets macOS 10.15 on Intel and macOS 11 on Apple silicon.

Set the optional `icon` field in the `macos` section to an `.icns` file. The packager embeds it as the setup app icon before signing.

Each payload source keeps its basename. The packaged app stores the manifest, theme, license, and payload ZIP archives in `Contents/Resources/InstallerPayload`. The archives preserve bundle modes, symlinks, resource metadata, and product signatures. Give sources that share most of their code, such as the formats of one plug-in, the same `solid_group` to compress them together. A repeat is found up to 64 MB back, so list them next to each other.

Setup stages files on the destination volume before publishing them. Ordinary folders merge by default, keeping existing files that are absent from the payload. Set `replace: true` to replace a whole folder. App and plug-in bundles and other folders with filename extensions require `replace: true`. A failed replacement restores the previous item when possible. Retry reapplies the selected items. Setup asks for administrator approval for system-wide destinations. It does everything that needs approval in one step, so it asks for the password once. Custom folders need approval too when the current user cannot write to them.

A trailing slash on `src` merges the contents of that folder into `dest`.

For system-wide destinations setup follows a symlinked folder only when root owns the link and only root can replace it. Installing behind any other link stops before anything changes, and cleanup leaves what is there and says so.

Setup installs `Uninstall <Product>.app` in `/Applications/Utilities`, or in `~/Applications` when nothing needed approval. Custom actions receive its path in `INSTALL_UNINSTALLER`. The packager puts it in `Contents/Helpers` of the setup app. Sign it before you sign the setup app. macOS can ask the user to allow access to a protected folder, such as Documents. If they refuse, uninstall removes the rest and lists what is left.

### Linux

`packager build` writes one executable and a `.tar.gz` holding it. Distribute the archive: a browser download loses its execute permission, and a file manager then does nothing when it is opened.

Everything installs for the current user without a password. `$(Home)`, `$(AppData)` (`~/.local/share`), `$(ProgramFiles)` (`~/.local/lib`) and `$(Bin)` (`~/.local/bin`) are built in. Files are renamed into place, so a running host keeps the copy it loaded. Setup leaves an uninstaller, whose path custom actions receive in `INSTALL_UNINSTALLER`.

The packager records which system libraries the payload links. Setup looks for them and offers to install the missing ones with apt, dnf, zypper or pacman, which asks for the password. Add package names for libraries outside the Reflex SDK's own in [requirements.cpp](code/common/linux/requirements.cpp).

The first part of the file is a static [launcher](code/launcher/linux/launcher.c). It explains in a dialog when the wizard cannot start because the system is too old or lacks a library. The wizard links the small XCB helper libraries statically for the same reason.

Building needs a C and C++ compiler, the SDK's Linux packages, `libc6-dev` static libraries and `binutils`. Build on the oldest distribution you support, because the result needs that glibc or newer. The prebuilt SDK v0.12.1 libraries crash on start-up when linked on Ubuntu 24.04. Build them from the SDK source on the same machine.

On every platform, successful installs save component choices, editable locations and visible custom checkbox selections in the vendor's `Installer` preferences. Products from the same vendor share choices by ID. Actions hidden by component filters leave previous choices intact.
