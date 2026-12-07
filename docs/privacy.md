# Privacy and network activity

Git Manager works with local repositories and stores preferences on the local
machine. It does not include a project analytics or telemetry service.

The application can make network requests as part of these features:

- Git operations contact the remotes you configure. Automatic fetch can contact
  them in the background when enabled.
- When author avatars are enabled, the application requests images from
  Gravatar using a hash of the commit author's email address. The service also
  receives the connecting IP address. Disable author avatars to avoid these
  requests.
- Optional commit-message generation sends the reviewed diff and prompt to the
  endpoint you select only after you click **Generate**. This can be a local
  server. API keys are taken from the request or an environment variable and
  are not saved in the generation preferences. The endpoint's own privacy
  policy applies.

Settings, repository paths, Git credentials, operation logs, saved drafts, and
recovery refs may contain private information. Review logs and screenshots
before attaching them to a public issue. Removing a Git ref or file does not
necessarily remove its contents from existing clones or hosting caches.
