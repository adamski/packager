#include "../../common/macos/macos.h"

#include <cstdio>
#include <libproc.h>
#include <unistd.h>

#import <AppKit/AppKit.h>

REFLEX_USE(Reflex);

static NSString * ProcessPath(pid_t process)
{
	char path[PROC_PIDPATHINFO_MAXSIZE];
	const auto length = proc_pidpath(process, path, sizeof(path));
	return length > 0 ? [[NSString alloc] initWithBytes:path length:NSUInteger(length) encoding:NSUTF8StringEncoding] : nil;
}

// One prompt covers the whole command. The first argument is the prompt, the rest are for /bin/sh.
static NSString * const kScript = @R"SETUP(
on run argv
	set commandLine to "/bin/sh"
	repeat with i from 2 to (count argv)
		set commandLine to commandLine & " " & quoted form of (item i of argv)
	end repeat
	return do shell script commandLine with prompt (item 1 of argv) with administrator privileges without altering line endings
end run
)SETUP";

Reflex::Int32 Installer::Platform::Authorize(ArrayView<CString::View> args)
{
	@autoreleasepool
	{
		// The prompt carries this app's name, so no other program may choose what it approves.
		auto parent = ProcessPath(getppid());
		if (!parent || ![parent isEqualToString:ProcessPath(getpid())]) return 1;
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];

		auto argv = [NSAppleEventDescriptor listDescriptor];
		for (auto & arg : args)
		{
			auto text = [[NSString alloc] initWithBytes:arg.data length:arg.size encoding:NSUTF8StringEncoding];
			if (!text) return 1;
			[argv insertDescriptor:[NSAppleEventDescriptor descriptorWithString:text] atIndex:0];
		}
		auto event = [NSAppleEventDescriptor appleEventWithEventClass:kCoreEventClass eventID:kAEOpenApplication targetDescriptor:nil returnID:kAutoGenerateReturnID transactionID:kAnyTransactionID];
		[event setParamDescriptor:argv forKeyword:keyDirectObject];

		NSDictionary * error = nil;
		auto script = [[NSAppleScript alloc] initWithSource:kScript];
		auto result = [script executeAppleEvent:event error:&error];
		if (result)
		{
			if (auto text = [result stringValue]) fputs([text UTF8String], stdout);
			fflush(stdout);
			return 0;
		}
		const bool cancelled = [error[NSAppleScriptErrorNumber] intValue] == userCanceledErr;
		NSString * message = cancelled ? @"Administrator approval was cancelled." : error[NSAppleScriptErrorMessage];
		if (message) fputs([message UTF8String], stderr);
		return 1;
	}
}
