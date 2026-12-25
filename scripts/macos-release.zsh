#!/bin/zsh -f
set -eu

action=$1
reflex=$2
repo=${0:A:h:h}
packager=$repo/output/macos/Release/packager/packager
release_secret=MACOS_SIGNING_CREDENTIALS

credential_string() {
	local field=$1 value
	if ! value=$(print -r -- "$credentials" | plutil -extract "$field" raw -expect string -o - - 2>/dev/null) || [[ -z $value ]]; then
		return 1
	fi
	print -r -- "$value"
}

required_release_field() {
	if ! credential_string "$1"; then
		print -ru2 -- "$release_secret is missing a non-empty string at $1."
		return 1
	fi
}

get_setup_path() {
	local setup
	if ! setup=$("$packager" get-output-path installer.cfg); then
		print -ru2 -- "$setup"
		return 1
	fi
	print -r -- "$setup"
}

package_dmg() (
	template=$repo/output/macos/Release/installer_template/installer_template.app
	if [[ ! -d $template ]]; then
		print -ru2 -- 'The installer template is missing. Run reflex build-packager first.'
		exit 1
	fi

	signing_variables=()
	if credentials=$("$reflex" get-secret "$release_secret" 2>/dev/null); then
		identity=$(required_release_field signing_identity)
		unset credentials
		signing_hash=$(security find-identity -v -p codesigning | while read -r index hash name; do
			if [[ $hash =~ ^[[:xdigit:]]{40}$ && ( $name == \"$identity\" || $hash == $identity ) ]]; then
				print -r -- "$hash"
				break
			fi
		done)
		if [[ -z $signing_hash ]]; then
			print -ru2 -- "The signing_identity in $release_secret was not found among valid local signing identities."
			exit 1
		fi
		identity=$signing_hash
		signing_variables=(--variables "REFLEX_CODESIGN_IDENTITY: \"$identity\";")
	else
		identity=$("$reflex" get INSTALLER_SIGN_IDENTITY)
		if [[ -z $identity ]]; then
			print -ru2 -- "Store $release_secret with reflex set-secret or set INSTALLER_SIGN_IDENTITY."
			exit 1
		fi
	fi

	"$reflex" generate macos "${signing_variables[@]}"
	"$reflex" build macos Release "${signing_variables[@]}"
	setup=$(get_setup_path)
	output=${setup:h}
	name=${setup:t:r}
	mkdir -p "$output"
	work=$(mktemp -d "$output/.installer.XXXXXXXX")
	volume=$work/volume
	mounted=false
	trap 'if ! $mounted || hdiutil detach -quiet "$volume"; then rm -rf -- "$work"; fi' EXIT
	mkdir "$work/image" "$work/release"
	app=$work/image/${setup:t}
	dmg=$work/release/$name.dmg
	"$packager" build --path installer.cfg --template "$template" --output-folder "$work/image"
	codesign --force --options runtime --timestamp --sign "$identity" "$app"/Contents/Helpers/*.app
	codesign --force --options runtime --timestamp --sign "$identity" "$app"
	codesign --verify --deep --strict "$app"

	icon_name=$(plutil -extract CFBundleIconFile raw -o - "$app/Contents/Info.plist" 2>/dev/null) || icon_name=
	icon=$app/Contents/Resources/$icon_name
	if [[ -f $icon ]]; then
		# Set the custom-icon and hidden flags on the mounted filesystem.
		cp "$icon" "$work/image/.VolumeIcon.icns"
		writable_dmg=$work/volume.dmg
		mkdir "$volume"
		hdiutil create -quiet -volname "$name" -srcfolder "$work/image" -fs HFS+ -format UDRW "$writable_dmg"
		hdiutil attach -quiet -nobrowse -mountpoint "$volume" "$writable_dmg"
		mounted=true
		xcrun SetFile -a C "$volume"
		xcrun SetFile -a V "$volume/.VolumeIcon.icns"
		chflags hidden "$volume/.VolumeIcon.icns"
		hdiutil detach -quiet "$volume"
		mounted=false
		hdiutil convert -quiet -format UDZO "$writable_dmg" -o "$dmg"
	else
		hdiutil create -quiet -volname "$name" -srcfolder "$work/image" -format UDZO "$dmg"
	fi

	codesign --force --timestamp --sign "$identity" "$dmg"
	if [[ -f $icon ]]; then
		# The DMG file's Finder icon is stored in its resource fork.
		(
			cd "$work"
			printf '%s\n' "read 'icns' (-16455) \"image/.VolumeIcon.icns\";" > DMGIcon.r
			xcrun Rez -append DMGIcon.r -o "$dmg"
		)
		xcrun SetFile -a C "$dmg"
	fi
	codesign --verify --strict "$dmg"
	mv -f "$dmg" "$output/"
	print -r -- "Created $output/$name.dmg"
	"$reflex" open --path "$output"
)

notarize_dmg() (
	setup=$(get_setup_path)
	dmg=${setup:r}.dmg
	if [[ ! -f $dmg ]]; then
		print -ru2 -- 'DMG is missing. Run reflex package . first.'
		print -ru2 -- "$dmg"
		exit 1
	fi
	codesign --verify --strict "$dmg"

	if credentials=$("$reflex" get-secret "$release_secret" 2>/dev/null); then
		apple_id=$(required_release_field notarization.apple_id)
		team_id=$(required_release_field notarization.team_id)
		app_password=$(required_release_field notarization.app_specific_password)
		auth=(--apple-id "$apple_id" --team-id "$team_id" --password "$app_password")
		unset credentials app_password
	elif credentials=$("$reflex" get-secret INSTALLER_NOTARY_CREDENTIALS 2>/dev/null); then
		if ! key_id=$(credential_string key_id) || ! private_key=$(credential_string private_key); then
			print -ru2 -- 'INSTALLER_NOTARY_CREDENTIALS must contain JSON strings key_id and private_key.'
			exit 1
		fi
		issuer_id=$(credential_string issuer_id) || issuer_id=
		key_dir=$(mktemp -d "${TMPDIR:-/tmp}/reflex-notarize.XXXXXXXX")
		trap 'rm -f -- "$key_dir/AuthKey.p8"; rmdir -- "$key_dir"' EXIT
		(umask 077; print -r -- "$private_key" > "$key_dir/AuthKey.p8")
		unset credentials private_key
		auth=(--key "$key_dir/AuthKey.p8" --key-id "$key_id")
		if [[ -n $issuer_id ]]; then
			auth+=(--issuer "$issuer_id")
		fi
	else
		profile=$("$reflex" get INSTALLER_NOTARY_PROFILE)
		if [[ -z $profile ]]; then
			print -ru2 -- "Store $release_secret with reflex set-secret or set INSTALLER_NOTARY_PROFILE."
			exit 1
		fi
		auth=(--keychain-profile "$profile")
	fi

	print -r -- "Submitting $dmg to Apple for notarization"
	if ! result=$(xcrun notarytool submit "$dmg" "${auth[@]}" --wait --output-format json); then
		print -ru2 -- "$result"
		exit 1
	fi
	print -r -- "$result"
	notary_status=$(print -r -- "$result" | plutil -extract status raw -o - -)
	if [[ $notary_status != Accepted ]]; then
		print -ru2 -- 'Apple did not accept the DMG. Use the submission ID above with xcrun notarytool log.'
		exit 1
	fi
	xcrun stapler staple "$dmg"
	xcrun stapler validate "$dmg"
	print -r -- "Notarized $dmg"
)

if [[ ! -x $packager ]]; then
	print -ru2 -- 'Packager is missing. Run reflex build-packager first.'
	exit 1
fi

case $action in
	package) package_dmg ;;
	notarize) notarize_dmg ;;
	*) print -ru2 -- "Unknown macOS release action: $action"; exit 1 ;;
esac
