# Installer keyboard navigation

The installer wizard must be usable with the keyboard on Windows and macOS, including the Debug preview.

- Use GLX tab cycling through `GLX::EnableTabNavigation` on the `FlowDialog`. Mark interactive controls with `GLX::kfocusable` and use the GLX focus highlight so the focused control is visible in every theme.
- Tab and Shift+Tab cycle through enabled controls on the current page in visual order, including footer buttons. Skip disabled or hidden controls and bring focused items in scrollable lists into view. On a page change, move focus to the first enabled tab stop on the new page.
- Return and keypad Enter activate the focused button, checkbox, or location row. If no actionable control has focus, activate the page's enabled primary button, such as Next, Retry, or Finish. Space activates a focused button or toggles a focused checkbox.
- Escape follows the current `FlowDialog` Back or Cancel action when it is enabled. While installation is running, Escape and the window close shortcut must leave the installation running. Native folder dialogs handle their own keys while open and return focus to the location row when dismissed.
- Keyboard activation uses the same actions and availability checks as clicks. It must respect license acceptance, component selection, and install progress. Each key press triggers at most one action, even when the control and its dialog both handle keyboard events.

Verify a keyboard-only run through license acceptance, component and location selection, installation options, Retry, and Finish. Check reverse traversal, visible focus, and disabled actions on both platforms.
