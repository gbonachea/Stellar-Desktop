# desktop-notifications

Implements `org.freedesktop.Notifications` and `org.desktop.Notifications` on the
session bus. A second instance refuses to take over an existing notification
server and exits with status 1.

History lives in memory for the current session and is exposed to the panel
calendar and Settings Center through `org.desktop.Notifications.GetHistory`.
