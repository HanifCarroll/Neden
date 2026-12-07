# Launch Neden Cloud

Production uses `neden-api.hanifcarroll.com` and
`neden.hanifcarroll.com/account/`. The API Worker is
`neden-api-production`, separate from the invited staging service.

## Billing and allowance

HC Studio LLC uses Stripe Checkout for the $10 USD monthly subscription.
An account can try 200 word lookups and 30 explanations or follow-ups without
a card or expiry. Paid members get 1,000 lookups and 300 explanations or
follow-ups per paid month. Each operation uses an allowance for its kind.
Translation consumes one explanation per API request. The first account to
claim a trial owns it. An email that has already claimed a trial does not
receive a second trial if the account is deleted.

Requests are limited to two concurrent operations per account. UTC daily
limits start at 2,000 total operations and 1,000 trial operations. At 800
total operations the Worker attempts one alert email. Trial operations stop
for the day at the trial cap. Definitive provider rejection restores account
allowance. An interrupted request with an unknown provider outcome keeps its
reservation charged.

## Before switching the desktop release

1. Pass the isolated D1 and Worker tests. Apply staging migrations, provision
   a staging-only `TRIAL_EMAIL_SECRET` as a Worker secret, and keep the test
   account in `SANDBOX_ACCOUNT_IDS`. In the staging environment, verify sign-up and a real verification email, trial use, Stripe test Checkout,
   Portal cancellation, the desktop OAuth callback, and Keychain restoration
   after quitting and reopening the desktop app.
2. In the HC Studio LLC account, verify live charges are enabled. Create a
   Neden Cloud product and a $10 USD monthly price. Enable period-end
   cancellation, invoice history, and payment method updates in a dedicated
   customer portal configuration.
3. Create a live webhook at `https://neden-api.hanifcarroll.com/v1/billing/webhook`.
   Select `checkout.session.completed`, `checkout.session.async_payment_succeeded`,
   `customer.subscription.created`, `customer.subscription.updated`,
   `customer.subscription.deleted`, `invoice.paid`, and
   `invoice.payment_failed`. The handler verifies the signature and reads
   current subscription status directly from Stripe.
4. Put `BETTER_AUTH_SECRET`, `TRIAL_EMAIL_SECRET`, `DEEPSEEK_API_KEY`,
   `STRIPE_SECRET_KEY`, `STRIPE_WEBHOOK_SECRET`, `STRIPE_PRICE_ID`,
   `STRIPE_PORTAL_CONFIGURATION_ID`, and `ALERT_EMAIL` in the production
   Worker secret store. Use a restricted live Stripe key scoped to the
   Stripe resources in `billing.ts` and `usage.ts`. Preserve
   `TRIAL_EMAIL_SECRET` through routine authentication secret rotations.
   Confirm the existing Cloudflare Email Sending sender remains verified.
5. Prepare and check the database from `apps/api` with
   `bunx wrangler d1 migrations apply neden-production --remote --env production`
   followed by `bun scripts/register-desktop.ts production`. Export any
   existing production database to a private path before applying migrations.
6. Run `bun run deploy:production` after the approved changes merge. Check
   `/health`, `/v1/config`, email delivery, and a trial lookup. Check Stripe
   webhook delivery status and inspect Worker error metrics.
7. From `apps/website`, run `bun run deploy:production` with the existing
   website analytics environment.
   Verify the account, terms, and privacy pages on the public domain.
8. Build the production desktop release with both CMake Cloud origins set
   to production. Test the fresh download and install, browser callback, and
   Keychain restoration. The desktop preview remains ad-hoc signed until
   Apple Developer ID signing is available.
