# Хендоф — 2026-12-02

## 0.9.20 — B114, передано після наскрізних виправлень

Пакет `build/packages/git-manager_0.9.20_amd64.deb` передано до документації. SHA-256 `0c291d788417962cef7f1999fc2844a3f650f6be61224f7a22a17f1c525057ae`, 12 185 672 bytes. Production зібраний у незалежному snapshot Ubuntu 24.04.5 / Qt 6.4.2 / GCC 13.2, без доступу до Git metadata checkout. Пакет містить helper та git-flow-next 2.1.0, без Debian revision.

Після запитання про фактичний рівень SmartGit відповідь залишилась чесною: повна відповідність ще не доведена. Закрито додаткові daily gaps, знайдені за кодом, референсами та офіційним manual: partial Conflict Solver Save Working/Ctrl+S/reopen; асинхронний standalone Apply/Pop із безпечним Working-only fallback; loading selection однієї pane; наскрізний name filter незалежно від status toggles. Fallback лишає stash, оскільки в ньому може лишатися staged-only версія.

Generic interactive rebase має незалежні base/onto та reviewed/stale guards. Native --rebase-merges зберігає labels/reset/merge commands; Modify/Reword merge і ordinary child Squash/Fixup у merge підтримуються за відсутності topology barriers. Explicit Flatten збережено. Batch Cherry-pick/Revert змішує ordinary/merge parent2 через durable native segments, із current-step guards, empty-Revert checkpoint, Skip/Continue/Abort/reopen та без повторного apply після ambiguous crash. Selected historical-file Cherry-pick переносить parent→commit delta, зберігає unrelated dirty state, показує штатний Solver і durable recovery. Complete не створює коміт; Abort переглядає CURRENT owned state й повертає лише ці шляхи.

Перший runtime прогін знайшов спільний crash у Merge/Flow/Subtree: recursive findChildren всередині historicalChangesActive викликався з focusChanged під час QWidget teardown. UI state queries замінено на weak QWidget operation pointers із qobject_cast/closing guard. Native empty Revert і два застарілі test assumptions виправлено. Примусовий RLIMIT_FSIZE виявив buffered flush risk Qt 6.4; додано AtomicSaveFile, переведено всі src атомарні writers, legacy UI failures більше не скидають draft/savepoint. Невдалі ранні reports збережені як історія діагностики, не доказ готовності.

**Фінальні результати:** `tests-atomic.log/xml` — 28/28 suites, а `ctest-28-details.log` підтверджує нуль failures/skips усередині Qt cases; `workspace-final.txt` — 29 pass; `workspace-x11.txt` — 6 pass; `conflict-x11.txt` — 4 pass. X11 повторює окремі UI-сценарії, це не додаткові незалежні функції. Пройшли також actionlint та два package verifiers: `mint-install.log` — actual APT install+dependencies+launcher/licenses/libs/helper/engine/X11 у чистому Ubuntu 24.04; `package-verification.log` — host Ubuntu 26.04 isolated startup і APT simulation 0.9.18 → 0.9.20. Main/History, Solver, stash fallback, generic onto та historical recovery screenshots переглянуті. Докази в `build/verification/b114/`, короткий індекс — `RESULTS.md`.

Відкриті межі: preserved topology rows не reorder-яться; сам merge не Split/Squash into parent; selected historical targets мають бути clean, gitlink/nested/D-F cases відхиляються. Локальні native fixtures не доводять усі реальні SSH/HTTPS credentials, усі великі репозиторії чи суб'єктивну зручність еталона. Discover/локалізація виключені, Subtree Reset відкладено. Особисте схвалення ще потрібне; ціль не закрита.

Commit/push не виконано через чинне обмеження доступу до Git metadata. Останній відомий опублікований success GitHub Actions — старий `44261294695`; він не перевіряє B114. Workflow має нові targets/Workspace slot і локальний actionlint pass; після доступної публікації потрібен actual remote run.

## 0.9.19 — B113, доставлено для особистої перевірки

Пакет `build/packages/git-manager_0.9.19_amd64.deb` передано користувачеві перед оновленням документації. SHA-256 `c252ebc360f7f0e0efd4c37c73bb00082c4dc00c23054bb4fb18af6f420bf5e4`; 11 979 638 bytes. Версія застосунку й пакета однакова, без Debian revision.

Після 0.9.18 додано Worktrees manager із Create/Open/Remove/Prune та збереженням унікальних detached-комітів у гілку; Reflog/Recover Commits із точним OID preview і відновленням через нову гілку; ordered batch Cherry-pick/Revert із Continue/Skip/Abort/reopen; Reword вибраного merge-коміту зі збереженням дерева й порядку батьків. Commit/Amend виконують native hooks у асинхронному helper без блокування GUI, з відновленням hook staging/message та notes/post-rewrite.

Звичайний і partial Unified staging використовують свіжі транзакції Index зі збереженням сторонніх staged bytes/flags/conflicts і явною відмовою на stale/lock/write errors. Stash доступний для untracked-only, підтримує симлінки; config/upstream writes перевіряються. Виправлено relative CLI paths, збереження вимкнених hotkeys, історично видалені зображення, contextual toolbar commands та пошук/навігацію в активному renderer, включно з великим Limited diff.

Збірка централізована в snapshot без Git metadata: Ubuntu 24.04.5, GCC 13.2, Qt 6.4.2, Git 2.43, git-flow-next 2.1.0. Початковий фінальний CTest run дав 34/35 suites; дві відмови NativeReplay виправлено, після чого пов'язаний run NativeReplay/NativeReplayOwnership/ConflictBlocks/ToolbarMenus пройшов 4/4. Отже всі 35 вибраних suites пройшли у своїх останніх запусках; одного повторного aggregate run не було. Workspace — 25 pass, 0 failures/skips. Окремий X11/Xvfb запуск пошуку й large comparison — 4 pass, 0 failures/skips; після popup fixture явно повертає foreground у середовищі без window manager. Production пакет після цих test-only правок не змінювався.

Чистий runtime Ubuntu 24.04 фактично встановив `.deb` із залежностями через APT, перевірив launcher/licenses/libraries/helper/Flow та X11 startup. Host Ubuntu 26.04 verifier пройшов isolated startup і APT simulation 0.9.18 → 0.9.19. Shell syntax та actionlint пройшли. Докази в `build/verification/b113/`: `tests-final.xml`, `replay-ready.xml`, `workspace-delivery.txt`, `workspace-x11-delivery.txt`, `mint-install.log`, `package-verification.log` і screenshots Main/History та нових діалогів. Повний upstream набір не повторювався.

Git metadata checkout недоступні за чинним профілем, тому commit/push не виконано. Read-only GitHub перевірка бачить останній опублікований успішний run `44261294695` від 2026-11-18; він не перевіряє поточний локальний snapshot. Оновлений workflow для Ubuntu 24.04 і нових suites ще потребує запуску після публікації змін.

Відкриті межі: generic Rebase --onto; selected historical-file Cherry-pick; batch із mainline > 1 разом зі звичайними комітами (явна відмова до змін, можна розділити batch); merge-preserving Modify/Squash topology; реальні SSH/HTTPS credentials та особиста оцінка UX. Discover і локалізація виключені, Subtree Reset відкладено користувачем. Повний паритет зі SmartGit і завершення цілі не оголошено; потрібне особисте схвалення.

## 0.9.18 — B103–B112, доставлено для перевірки

Пакет `build/packages/git-manager_0.9.18_amd64.deb` передано користувачеві до оновлення документації. SHA-256 `0c975655d6f687519c3fc9cf866dd3ff315c6f619135e245e8861daab9e9d133`. Конфлікти вирішуються окремими блоками з поясненими джерелами; stash має опис і точне відновлення; dirty Pull/Reword мають guarded stash recovery. Commit зберігає staged bytes, чернетку, selection і компонування; статуси файлів розрізняються формою; базові клавіші й один екземпляр працюють через штатні дії.

Зібрано на Ubuntu 24.04 / Qt 6.4, у snapshot без Git metadata. Чистий runtime Ubuntu 24.04 встановив залежності через APT і запустив пакет через X11/Xvfb; host Ubuntu 26.04 verifier перевірив launcher/runtime/engine, фактичний запуск і APT simulation. Qt dependency alternatives зберігають мінімальні версії та враховують перейменування пакетів зі збереженим SONAME. Engine 2.1.0 включено з ліцензією.

У фінальному стані пройшли 16 цільових suites після виправлення знайдених відмов; окремий Workspace — 23 Qt cases без skips. Фінальні докази в `build/verification/b103`: `final-actions.xml`, `clipboard-final.xml`, `workspace-final.txt`, `mint-install.log`, `package-verification.log`; Main/History та Conflict Solver screenshots переглянуті. Повний upstream набір не повторювався.

Чинний профіль не надає доступу до Git metadata checkout, тому нових commit/push не було. Останній опублікований GitHub Actions run `44261294695` успішний, але не перевіряє цей локальний snapshot. CI переведено на Ubuntu 24.04, локальний actionlint пройшов. Особисте схвалення користувача очікується. Після прямого уточнення щодо повноти запущено системний аудит B113 та виконавців ширших виправлень для 0.9.19; загальну ціль не закрито.

## 0.9.5 — errors, tracking та review після Fetch

Пакет передано до документації: `build/packages/git-manager_0.9.5_amd64.deb`; SHA-256 `a17f0afa97aa7cb314287d1d2495246260216b773b1442edcef4d758c8d46792`. Common errors **12 pass**, OperationErrors **18**, BranchTracking **24**, BranchNaming/IndexEditorDeletion пройшли; PushWorkflow/CommitWorkflow пройшли з localhost permission (перший sandbox run заборонив bind, це не app failure). Actual package verification та upgrade 0.9.4 → 0.9.5 пройшли, лог `/tmp/git-manager-0.9.5-verify.log`. Реальний workspace upstream відновлено окремим config-only ремонтом; коміти/Index/Working не змінювалися. Нові перевірки відтворюють actual toolbar Pull без upstream і guarded Track and Pull. Повний upstream набір локально не повторювався.

## 0.9.4 — іконка панелі задач

Передано `build/packages/git-manager_0.9.4_amd64.deb`: named application artwork key для desktop/Wayland і успадкована app icon у Git Flow замість command window icons. Package verifier перевірив запуск/engine/launcher/asset bytes та upgrade 0.9.3 → 0.9.4; KDE lookup з розпакованого пакета повертає новий icon path. SHA-256 `b08dfecdcf567740804221dece4fcf344a9db5d5012bd411cea5827daf8478f3`; лог `/tmp/git-manager-0.9.4-verify.log`. Візуальний результат у панелі задач після встановлення ще очікує перевірки користувачем. Документація оновлена після доставки.

## 0.9.3 — B069–B072

Передано `build/packages/git-manager_0.9.3_amd64.deb`: без package revision, повернуто global unpublished orange разом з active outgoing/incoming, Force Compare для large diff зі збереженням renderer, Options без horizontal scroll і з vertical лише за потреби, новий оригінальний PNG app icon. CommitPublication **9 pass**, SettingsDialog **10**, цільовий Workspace **9**, SideBySideDiff **13**, без skips; screenshots переглянуті. Виявлений teardown crash Force Compare виправлено до доставки. Package verifier перевірив actual launch/engine/libs/launcher, точні bytes іконки та apt upgrade simulation зі встановленого 0.9.2. SHA-256 `8669fd8fbd4ea09ad3b2fd74c77e2a5d9892c7591ee9e6ddafdc71d1472b0c46`; логи `/tmp/git-manager-0.9.3-{reviewed-logic,reviewed-workspace,reviewed-side,verify}.log`. Пакет надано перед оновленням документації за прямим пріоритетом користувача. Особиста перевірка користувачем ще очікується.

## 0.9.2 — щоденні Git-сценарії та нові шаблони

За прямим уточненням користувача поточна версія **0.9.2**. Пакет `build/packages/git-manager_0.9.2-1_amd64.deb` передано для особистої перевірки. Перевірено реальний запуск, launcher, runtime libraries, git-flow-next 2.1.0 та apt upgrade simulation зі встановленого 0.9.0. SHA-256: `263f7276466c5b0c408b854e4a35e2a849e5b5aba292d62cd896c2025dae0d16`; журнал `/tmp/git-manager-0.9.2-package-verify.log`.

Готові сценарії: selected-file Commit із відокремленим стороннім staging, standalone Amend, багатофайловий Discard, blocked Checkout із Commit/Stash/Cancel, окремий Conflict Solver за double-click, видимі Abort/Continue, terminal dialog close, fetched feature upstream перед Flow parent, описовий non-fast-forward, upstream deletion review, orange outgoing/green incoming, HEAD-bound workspace, widths/State словами й centered chevrons. Generate Message має reviewed diff, endpoint/model, Cancel/preview/explicit Apply та stale guards. Templates → Examples містить 9 явних прикладів без зміни власного default.

Локальні цільові перевірки пройшли після інтеграційних виправлень: CommitWorkflow **19**, CommitPublication **8**, BranchTracking **11**, ClipboardActions **6**, DiscardSelection **18**, OperationErrors **14**, ConflictSolver **13**, FilePresentation **4**, commitMessageTemplate **9**, SplitCheckpointGc **10**, InteractiveRebase **32**; Flow та інші suites — у BACKLOG/DEVELOPMENT. Вісім Workspace сценаріїв перевірено з повтором двох screenshot slots після створення вихідної директорії; screenshots Main/History переглянуті. Повний upstream CTest не повторювався.

Code head `ae6f2c5a` запушений у `feature/smart-actions`. [GitHub Actions 40191241756](https://github.com/just-better-code/git-manager/actions/runs/40191241756) **успішний**: 25 CTest suites без failures/skips, вісім Workspace сценаріїв (10 pass із init/cleanup), release contracts, actual package verification і upload artifacts. Завантажені reports та пакет збережені в `build/verification/ci-0.9.2/`, SHA-256 артефакта збігається із супровідним checksum; metadata Version/Architecture перевірені. Release job коректно skipped для feature push. B065 release/tag workflow готовий, але реальна main publication ще не доведена. Main не зливався. Ціль активна до особистого схвалення пакета; Subtree Reset відкладено, весь напрям subtree має найнижчий пріоритет. Нижче — історія попередніх поставок.

Наступні випуски за новою вказівкою користувача мають використовувати patch-версію без окремої числової package revision. Поточний уже переданий пакет не перебудовувати; CMake/packaging змінити при наступному випуску. Це правило внесено до AGENTS і BACKLOG.

## Фіналізація 0.9.0 — схвалення користувача та CI

Користувач схвалив реалізацію й переніс залишок беклогу до наступних цілей. Остання умова до закриття — справний GitHub workflow. Фінальна версія **0.9.0**, попередня 0.3 відкликана. Нових функцій із беклогу не починати.

Upstream workflow використовував master/Gittyup tags, старі binary names/artifacts, recursive submodules, сторонні Flatpak/Pages/release jobs і не готував наш engine. Замінено на Linux CI для push/PR/manual, read-only token, direct submodules, system dependencies, pinned git-flow-next, app+core tests, перевірений `.deb` artifact та reports/screenshots. Automatic publishing вилучено. Actionlint пройшов. Фактичні GitHub checks і артефакт пакета доступні на [сторінці workflow](https://github.com/just-better-code/git-manager/actions/workflows/build.yml).

GitHub CLI налаштований користувачем у keyring; перевірений vendor binary — `build/tools/ci-validation/gh_2.103.2_linux_amd64/bin/gh`. Доступ до private repo та SSH підтверджені. Нові checks використовують поточну feature-гілку й наявний [PR #1](https://github.com/just-better-code/git-manager/pull/1). Main не зливався, нові releases/tags не створювались.

Локальна збірка 0.9.0 успішна. У CI selection дев'ять suites пройшли з першого прогону; GitFlowRemoteStart мав застаріле очікування відкритого Fetch і після actual Advanced click — **7 pass**. Git/state assertions збережені. Чотири Workspace slots — **6 pass**, нуль skips. Логи `/tmp/git-manager-final-ci-{build-retry,tests,workspace}.log` і `/tmp/git-manager-ci-start-test.log`. Пошкоджений після перерваної збірки generated crypt_openssl.c.o перевидалений і перебудований; source/dependency logic не змінена.

За прямим дорученням користувача README переглянула Luna; застарілий Alpha/status/tab опис та повтори прибрані, походження/MIT/Codex/Lucide/Feather збережені. Видалено 21 старий локальний upstream tag; remote tag namespace був порожнім. OID-перелік збережено в ignored `build/verification/retired-upstream-tags.txt`.

## R12 — Finish: Create merge commit

Після доставки R11 проведено вузький аудит чинного Git Flow. Припущення про ігнорування Advanced message відкинуто: поля вже синхронізовані. Фактично відтворено, що видиме Create merge commit із configured FF робить fast-forward, отже не створює коміту й не використовує введене повідомлення. UI Strategy default тепер передає `--no-ff` для Merge. Explicit Advanced FF choices та backend Configured semantics не змінені.

FlowFinishOptions **13 pass**: реальні UI radio Merge/Squash × main/Advanced повідомлення, фактичні commit message/parents/tree, explicit FF choices та recovery. Full/Light toolbar primary **4 pass**. Логи `/tmp/git-manager-r12-{finish,primary}.log`, без skips; повний upstream CTest не повторювався. Нових функцій не додано.

Code commit **`ec554c9a`**, після configure з актуальним build hash зібрано й доставлено **`build/packages/git-manager_0.2.0~alpha.1-12_amd64.deb`**, Ubuntu 26.04 amd64. Верифікація: launcher/runtime/licenses, engine 2.1.0, реальний запуск 4 секунди, apt simulation **10→12** (на хості досі встановлено R10). SHA256 `d32c8e3101ba827251ba0d5f74478734d1ac4d767cf6bd28030414a8779dae84`; логи `/tmp/git-manager-r12-{configure,package,package-verified}.log`. Пакет надано одразу після перевірки; push не було. Для особистого огляду використовувати R12 замість R11.

Запитано відгук користувача про поточний етап (Flow/Discard/toolbar/Files filters). Загальна ціль **0.3 active**, не завершена й не схвалена. Другорядних сценаріїв до огляду цього набору не починати.

## R11 — зауваження користувача перед наступним білдом

Роботу відновлено за прямою вказівкою користувача. Пріоритет B036–B044, після них — Ubuntu `.deb`. Другорядних сценаріїв не починати. Повна ціль **0.3** активна й не схвалена користувачем. Попередня пауза більше не діє.

- Git Flow primary прямо показує Start Feature / Integrate configured parent / Finish Feature. Реальні натискання Full/Light виконують інтеграцію й finish. Окремі Start/Integrate/Finish/Configure форми за новими референсами, Advanced згорнутий. Після screenshot QA прибрано успадковану висоту прихованих configuration pages, збережено достатню ширину input; Finish має три radio.
- Explicit Fetch приносить remote parent commits через protected fast-forward; divergence/checked-out parent/stale state зупиняють операцію. Delete Remote виконується після local finish із exact-OID lease, без tag push. Failure має durable cleanup recovery, Retry/Keep Remote; Continue не повторює Fetch.
- Discard — конфігурована toolbar-кнопка зі штатною HEAD-семантикою selected index + Working після підтвердження. Paths захоплюються до діалогу, інші staged/Working/untracked bytes лишаються.
- ПКМ dropdown відкриває те саме меню; standalone Flow/Fetch/Sync/Apply actions без dropdown, іконки та persistence. Qt Flow menu треба читати через defaultAction()->menu(); дублювання explicit button menu ламало primary label, виправлено.
- Plugins framework/UI/assets/docs видалені. Корисні whitespace/line-length checks — native DiffChecks, added-only, byte ranges та explicit fixes. Data-only options не включають приватні Scintilla headers; legacy preferences читаються як fallback.
- External Diff/Merge видалені повністю, regular editor/file manager/terminal і builtin Conflict Solver залишені. About/власний changelog/git-fork актуалізовані, Support Us/Donate прибрані також із updater та старої index-сторінки docs.
- Шість persisted Files-фільтрів — inline icon buttons біля text filter, чинна спільна логіка без дублювання. Main/History і narrow History переглянуті. Settings/Options зберігає користувацький розмір при page switch/hide/show, scroll area підтримує малі екрани.

### Фактичні перевірки цього відновлення

Центральна збірка app і змінених test targets успішна, включно із заключною Flow-форми. Повний upstream CTest не повторювався. Всі Git-записи лише temp repositories/bare remotes.

- FlowToolbar **11 pass**, `/tmp/git-manager-r11-flow-ui-verified.log`; повний primary button roundtrip Full/Light, actual tree/refs та no unintended push. Після заключної layout-only правки — **4 pass** actual Full/Light roundtrip, `/tmp/git-manager-r11-forms-verified.log`; усі вісім Start/Integrate/Finish/Configure screenshots переглянуті, порожня висота зникла.
- GitFlow explicitFetch/remoteCleanup/conflictRecovery **9 pass**, `/tmp/git-manager-r11-flow-core.log`; sequential release/hotfix recovery **6**, `flow-recovery.log`.
- DiscardSelection **4**, `discard.log`; DiffChecks **5**, `checks.log`; SettingsDialog **9**, `settings.log`; ToolbarMenus **6**, `menus-verified.log`; CommandIcons **4**, `icons.log`; Workspace Files filters/narrow History/builtin conflict/Main+History **6**, `workspace-final.log`. Всі короткі назви logs мають prefix `/tmp/git-manager-r11-`; нуль skips.
- Screenshots `build/verification/revision11/`: Main/History, Files filters, narrow History, About із власним changelog, palette/DPR, toolbar та Flow forms. Згенеровані HTML для build QA вручну скопійовані з build/release/docs у build/release/Resources; install/package rules уже включають ці HTML.
- Початкові failures виправлені: ILexer include leak; Flow ПКМ через QAction fallback; async context readiness у standalone toolbar fixture. Зламаний проміжний Flow run після explicit setMenu зупинено (exit130); не є остаточним результатом.

### Доставка

Етап зафіксовано в **`67dcbe1c`**, після configure з actual hash зібрано **`build/packages/git-manager_0.2.0~alpha.1-11_amd64.deb`**, Ubuntu 26.04 amd64. `verify-package` пройшов: launcher/licenses/runtime libraries, git-flow-next 2.1.0, реальний запуск 4 секунди та apt simulation **10→11**. Новий README і власний changelog підтверджені всередині архіву, plugin/mergetools assets відсутні. Логи `/tmp/git-manager-r11-{configure,package,package-verified}.log`; SHA256 `0d1c5e1ba4548e4f3a0085738f23fa21e5fc095eaea1684dc3820002e9bcd9aa`. Файл наданий користувачеві одразу після верифікації. Жодного push не виконувалося.

Тепер потрібна особиста перевірка користувачем перед схваленням. Нових другорядних сценаріїв не починати. Загальна ціль залишається active, не complete і не paused.

### Раніше завершені частини R11

Bisect Run/Try Commit — `bb7bf9cc`, 27 pass. До останніх зауважень перевірено SubtreeIntegration 13, SubtreeWorkflow 11 (actual committed blobs/parents після checked force Index::reload), WorkspacePanels 7 + final root coverage 4, RemoteActions Sync/Pull 12 та Workspace 19. Це попередні цільові результати, не нові прогони. Після зауваження користувача ці напрями не розширювалися; наявні напрацювання збережені.

Залишок повного паритету — у SMARTGIT-PARITY: зокрема merge-preserving interactive rebase/advanced shortcuts, Subtree Reset semantics та інші відкриті сценарії. Не видавати проміжний пакет за завершення 0.3.

## Revision 10 — поточний етап

- `be888ac8` — B020: 15 оригінальних монохромних MIT glyphs, лише погоджені Stage/Unstage/History/Merge/Rebase/Amend та всі Git Flow states/actions. Stage уточнений за референсом до document/check, Unstage — document/minus. Upstream Lucide assets, ISC/Feather notices й application git-fork не змінені; README подяка збережена й доповнена. Icons::flow використовує наявний palette/DPR renderer. Menu/toolbar/dialog mappings єдині; поведінка Git Flow не змінена.
- `4a96c0b9` — Step завершує Pick/Reword/Squash/Fixup group без заміни reviewed messages/opcodes; зберігає Edit/Split pause та Author identity. Native break має session/done/todo/source/baseline checkpoint; Continue/Amend/reopen/conflict та post-rewrite mappings підтримані. Replacement intent пишеться до journal update, retry ідемпотентний. Review знайшов duplicate break після native dirty refusal: existing pending marker валідовується й повторно використовується, regression перевіряє одну паузу та exact tree.
- B033 припущення не підтвердились: primary Commit уже був enabled для valid repo, а Abort output уже додавався до prefix. Реальні toolbar click/menu QAction на clean Edit/final Split piece відкривають recovery, завершують native Continue без Push; private bytes збережені. Failed Split Abort із HEAD.lock зберігає diagnostic і дозволяє retry. Production enable/output logic не змінювали, додано стабільне ім'я menu action та перевірки.
- Фінальні результати: InteractiveRebase **32 pass** (`/tmp/git-manager-revision10-rebase-final-detailed.log`), NativeHistoryRoutes **8** (`ui-final-detailed.log`), CommandIcons **4** (`icons.log`), Workspace Main/History + toolbar persistence **4** (`workspace.log`), FlowToolbar UI **3** (`flow-ui.log`). Скорочені names мають prefix `/tmp/git-manager-revision10-`; нуль skips, повний CTest не запускався. Screenshots `build/verification/revision10/` переглянуті: Main/History, Flow, light/dark DPR sheet.
- Початкові test-only виправлення: include git/Config.h; branch lock не впливав на Abort, бо branch уже мав original OID — використано HEAD.lock. Pixel assertion мав exact RGB для premultiplied antialiasing, уточнено ±1 channel як у наявному Workspace test; renderer не змінений. Основний Step прогін 31 pass; після concrete review bug виправлення фінальний 32 pass. Builds централізовані після production/test freeze, source/test та assets-only thaw узгоджені.
- Пакет `0.2.0~alpha.1-10` зібраний після configure на code commit `4a96c0b9`. Перевірені launcher/licenses/runtime, git-flow-next 2.1.0, реальний запуск 4 секунди й apt simulation upgrade **9→10**. Журнали `/tmp/git-manager-alpha1-revision10-{package,verification}.log`; SHA256 `b0fe1442da589a13123ec8aa8cbd50082bd8853d9f4c93095100758d8be8b866`. Файл наданий користувачу одразу після перевірки. Жодного push не виконувалось.
- Далі: merge-preserving interactive topology/advanced autosquash/coalesce, subtree Reset/automatic subtree-aware Merge/Cherry-pick, automated Bisect Run/Try Commit та решта повного parity-переліку. B032 aggressive-GC — окремий непідтверджений probe. B020 реалізовано, візуальне схвалення ще очікується. Гол active, не пауза й не завершення 0.3.

## Revision 9 — попередній завершений етап

- `626c28f1` — Git Flow Track із configured remote/literal prefix та Start Configured/Fetch/No Fetch. GitFlowRemoteStart 7 pass без skips на pinned 2.1.0: Full/Light, remote-only decoys, actual local tracking/upstream, явні fetch overrides; finish/recovery options не змінені.
- `89a9109d` — historical Author/name/email/date, quick Modify/Split/Edit Message/Edit Author/Squash Selected, root-aware Split із staged pieces, interrupted preparing, missing-parts/Restore/Continue Anyway/reopen/Abort; Modify Step наступного Pick/Edit. Complex next action groups явно відхиляються без зміни reviewed semantics. Native Git лишається sequencer; автоматичного Push немає.
- SubtreeDiscovery — async value-only worker із generation/cancel та cache HEAD/refs/config/shallow. Genuine local refs у Subtrees, remote folder icons, captured Record для Pull/Split/Push, prefix history із відновленням попереднього path filter, actual raw-root graph markers. Watcher відстежує shallow за незмінних refs. Metadata-only reset не перевибирає HEAD у графі.
- Успадкований Gittyup findCommit date cutoff підтверджено в base `0115d943` і прибрано: OID lookup не припускає монотонних timestamps. HistoryActions fixture залишає reversed dates/query row order, перевіряє actual menu/context presets і Cancel без Git-записів. Enabled states оновлюються від selection, а не лише focus.
- Фінальні перевірки: InteractiveRebase 24 pass (`/tmp/git-manager-revision9-rebase-verified.log`), HistoryActions 8 + SubtreeNavigation 6 + NativeHistoryRoutes 5 + FlowSequentialRecovery 6 (`integration-verified.log`), FlowRemoteStart 7 (`flow-remote.log`), Workspace Main/History/Commit/file navigation 5 (`workspace.log`). Скорочені logs — із prefix `/tmp/git-manager-revision9-`. Нуль skips; повний CTest не запускався. Screenshots Author/root-Split/Flow і full/squash subtree в обох перспективах переглянуті.
- Початкові збої закриті до результатів вище: enum role cast, private test accessor, Git pretty `%x00` framing, fresh alternate-index refresh перед diff-files, власні Split untracked paths перед штатним Abort, viewport/layout readiness контекстної fixture. Git assertions не послаблені. Source/test freeze скоординований, паралельних build не було; immutable test binaries інколи запускалися під час збирання інших test targets.
- Локальний `git-manager-dev` skill доповнений conditional `references/native-workflows.md` через skill-creator; quick_validate успішний. Збережені raw-parent/shallow, editor quoting, private-index/stat та Split Abort/checkpoint прийоми; AGENTS також оновлений.
- Пакет `0.2.0~alpha.1-9` зібраний після configure на code commit `89a9109d`; пройшов launcher/runtime/licenses, pinned Flow 2.1.0, реальний запуск 4 секунди й apt simulation **6→9**. Журнали `/tmp/git-manager-alpha1-revision9-{package,verification}.log`. Файл і сценарії надані користувачеві одразу після перевірки. Жодного push не виконувалося.
- Залишок: advanced Step/action groups/merge-preserving rebase/autosquash, subtree Reset/automatic subtree-aware Merge/Cherry-pick, решта повного parity-переліку та B020 іконки останніми. B032 aggressive-GC checkpoint anchor — окремий не підтверджений native probe, не твердження поточного recovery. Нових напрямів перед доставкою цього пакета не додавати. Гол не ставити на паузу без нової вказівки користувача.

## Revision 8 — попередній етап

- Коміт `1f08638a` — native Interactive Rebase, Bisect і Subtree Add/Pull/Split/Push з меню, context actions та configurable toolbar. Всі production/test sources були frozen перед центральною збіркою; worker-и захоплюють value snapshots, native write dialogs відстежуються RepoView і блокують закриття до завершення.
- Interactive Rebase: root та діапазон selected→HEAD, reorder/Pick/Reword/Edit/Squash/Fixup/Drop; явні flatten/published confirmations; Edit → stage у workspace → Amend Paused Commit → Continue. Commit/Continue/Abort обходять старий libgit2 sequencer; автоматичного Push немає. Protect untracked/ignored collisions охоплює проміжні/цільові дерева, не блокує сторонній ignored build/. Raw parent не дає переписати shallow boundary як справжній root; assume/skip hidden flags відхиляються. Missing private manifest лишає native Abort.
- Bisect: ancestor/non-ancestor bounds, Mark Good/Bad/Skip, first bad/ambiguous, reopen, guarded Reset. Owned --no-checkout session матеріалізує кандидата через --no-overwrite-ignore; ignored collision лишає Retry Checkout. Active session має clickable status і BISECTING у заголовку; external native session/linked worktree перевірені.
- Subtree: full/squash Add/Pull, optional remote/local branch, Split із annotation/rejoin та guarded local fast-forward; Push explicit split OID без force. Native conflict не скидається автоматично. Discovery metadata/native trailers асинхронне, configuration зберігається лише після успіху й повторного lock/fingerprint check. BISECT_START відхиляє сторонню незавершену операцію.
- Перевірки: BisectWorkflow 15 pass і SubtreeWorkflow 7 (`/tmp/git-manager-revision8-workflows.log`); InteractiveRebase основний прогін 10 pass, final external slot 3 (`rebase-external-final.log`); NativeHistoryRoutes final 5 (`history-final.log`), Workspace Main/History/Commit 4 (`workspace.log`). Усі скорочені назви — з prefix `/tmp/git-manager-revision8-`. Full CTest не повторювався. Screenshots `build/verification/revision8/` переглянуті, recovery ущільнений.
- Початкові compile-only правки: explicit raw-string delimiter для shell helpers, QStringList concatenation, wrapper copy для non-const upstream API, fixture const qualifier. External editor fixture потребував shell quoting шляху з пробілами; production helper вже це робив. Native UI fixture чекає готовності worker після зміни Git state та натискає реальну Yes button, без послаблення assertions.
- Пакет `0.2.0~alpha.1-8` зібраний після configure на code commit `1f08638a`; пройшов launcher/runtime/licenses, git-flow-next 2.1.0, реальний запуск 4 секунди та apt simulation **6→8**. Журнали `/tmp/git-manager-alpha1-revision8-{package,verification}.log`. Файл і готові сценарії одразу надані користувачеві; жодного push не виконувалося.
- Наступне: Edit Author / Split Commit-Step та history shortcuts; subtree navigation/category/root markers/доведена Reset semantics; решта повного parity-переліку. B020 іконки лишаються останніми. Не повертати гол на паузу без нової прямої вказівки користувача.

## Revision 7 — попередній етап

- `9e636380`: phase-aware Flow recovery та чесний partial Abort. GitFlowSequentialRecovery — 6 pass (4 release/hotfix × Continue/Abort-second) із pinned engine 2.1.0, reopen UI, durable finish options, exact base/topic/tag refs/content та unchanged remote.
- `d9928556`: Delete from Index draft → Save Index, presence-aware native Undo/Redo. IndexEditorDeletion — 12 pass: tracked/added/unborn/split/linked, deletion vs empty file, стороннє staging/flags, Working bytes, stale/lock, Cancel/reload, empty/nonempty/absent UndoRedo.
- `e5107ecb`: Local Recover Saved Staging…, additional branch Fetch More, окремий Set Depth. UndoIndexRecovery — 17 pass + final UI3; RemoteHistory local8 + real transport3. Recovery відновлює explicit paths, не повний index без вибору; backup retained, HEAD/refs/Working unchanged. Nested symbolic branch target явно відхиляється.
- Final build application і targets успішні. Журнали `/tmp/git-manager-revision7-{build-ready,remaining-build,history-final-build}.log`; перший build-ready завершив app/new recovery/index/Flow, але зупинився на відсутньому Config include у RemoteHistory test. Include виправлено до remaining/final builds. Початкові native compile fixes: bundled disconnect API має callbacks argument; const captured Remote потребує окремого wrapper copy.
- Test logs: `/tmp/git-manager-revision7-{index-deletion,undo-recovery,recovery-ui-final,flow-sequential,remote-history-final,depth-transport-final,workspace,remote-actions}.log`. Workspace5 (native IndexEditor, Main/History, Local selection) і RemoteActions11 (обидва Sync orders/merge policy, stop-on-error та pinned dropdown) пройшли. Повний CTest не повторювався.
- Actual depth test виявив, що named libgit2 fetch оновлює custom passive configured destination навіть із явним canonical refspec. Виправлено transient anonymous remote без passive mappings; normal Fetch лишився штатним. Перевірено depth2→5→3→complete, незмінність локальної review гілки/custom config, символічний destination guard, close-active-query. Added insteadOf case звіряє raw URL під config lock, resolved URL використовується лише для transport identity.
- Переглянуті screenshots `build/verification/revision7/`: Main/History, Index Editor, Recover Saved Staging, Fetch More, Set Depth, second-conflict release/hotfix recovery. Виправлено clipped Restore Selected Staging та stale Nothing selected status; повторено лише відповідний UI slot.
- Revision 7 пакет зібрано й перевірено: launcher/runtime/licenses/git-flow-next 2.1.0, справжній чотирисекундний запуск, apt simulation upgrade **6→7**. Журнали `/tmp/git-manager-alpha1-revision7-{package,verification}.log`. Файл і готові сценарії надано користувачеві; жодного push не виконувалося. Іконки B020 не змінювалися. Нові функціональні залишки не підміняти косметичним B020; ціль 0.3 ще не оголошувати досягнутою.

## Фіналізація revision 6

- `4bfc698c`: Local Reset Soft/Mixed/Hard з graph target; Move/Rename зі збереженням окремих staged/working bytes; raw LF/CRLF; opt-in Clone history depth; source-aware overview головного diff.
- `97e1814f`: dropdown перенесено з Pull на Fetch, duplicate Fetch прибрано; Fetch All / Fetch More… збережені, міграція лише exact default toolbar.
- `ffbd54f6`: Undo message suggestion без втрати наявної чернетки; перший Push створює гілку/tracking після success, видимі помилки; configured remote/target працює без cached upstream ref; branch tracking labels і помаранчеві local-only commits.
- Перевірки першого етапу: ResetWorkflow 17 pass, WorkingFileOperations 25, SideBySideDiff 46, цільовий Workspace 4; CloneDepth controls/negative 4 та actual full/shallow worktree/shallow bare 5. Журнали `/tmp/git-manager-revision6-{ResetWorkflow,WorkingFileOperations,SideBySideDiff,Workspace,CloneDepth,clone-transport}.log`.
- Прямі репорти: Undo draft 4 pass, BranchTracking 4, Fetch dropdown 3, toolbar migration 3, CommitPublication 3; PushWorkflow 14 локальних + 3 actual server rejection. Журнали `/tmp/git-manager-revision6-{undo-draft,tracking,fetch-menu,toolbar,publication-final,push-local,push-server}.log`. Main/History, overview, clone-depth, branch-tracking і publication screenshots у `build/verification/revision6/` переглянуті.
- У review виправлено wrong-remote Push при відсутньому cached upstream, пропущений pre-push stdout у Details, topmost orange dot під clean Working row і bounded/cancel/cache для graph classification. Початковий publication fixture помилково очікував dirty при однаковому tree; виправлено fixture, не production semantics. Повного CTest не запускали.
- `cf7b40a9` B021: legacy Show Tree View видалено повністю, включно з TreeWidget/ColumnView і renderer mode у Location. Основний DoubleTree файлів, history path filter TreeModel, branches tree й обидві перспективи залишаються. Завершальна збірка application/Workspace/PushWorkflow успішна (`/tmp/git-manager-revision6-finalize-build.log`). Цільовий Workspace: 20 pass решти сценаріїв, Commit dialog slot після виправлення obsolete provider-row assertion — 3 pass; Push UI — 5 pass. Перевірено toolbar legacy ID, Main/History, всі focus/maximize команди, narrow metadata, file navigation, staged/native commit bytes. Журнали `/tmp/git-manager-revision6-final-{workspace,commit-dialog,push-ui}.log`; screenshots `build/verification/revision6-final/` переглянуті.
- Пакет revision 6 зібраний і перевірений launcher/runtime/licenses/engine, справжнім чотирисекундним запуском і apt simulation upgrade **5→6**. Журнали `/tmp/git-manager-alpha1-revision6-{package,verification}.log`. Користувачеві надано файл і готові сценарії. Жодного push не виконувалося; загальна ціль 0.3 не завершена й переходить на паузу за вказівкою користувача.
- B020 після відновлення: тільки Stage, Unstage, History Perspective, усі Git Flow adaptive/advanced states, Rebase, Merge, Amend Commit. Жодних icon assets/mappings поки не змінювали.

## Попередня revision 5

Цільовий фінальний реліз гола — **0.3** (останнє уточнення користувача). Поточна проміжна збірка — Alpha 1 revision 5. Зафіксовані `673a5bdc` groups/search, `a64b9782` Flow finish options/recovery, `f95311ad` selective/rename stash, `47d0af65` Index Editor navigation/overview, `8de56c34` B013 External Tools, `cc5167b0` B014 branch-name space replacement. Усі ці етапи перевірені й включені до revision 5; повна parity та особисте схвалення користувача ще попереду.

Докази нового етапу: `/tmp/git-manager-revision5-build.log` — gittyup і цільові tests зібрані; RepositoryGroups 4 pass (`RepositoryGroups-final.log`), IndexEditorNavigation 5 pass + фінальний screenshot slot 3 pass (`IndexEditorNavigation.log`, `navigation-final.log`), FlowFinishOptions 9 pass решти сценаріїв + виправлений UI slot 3 pass (`FlowFinishOptions.log`, `FlowFinishOptions-final.log`), legacy GitFlow 14 pass (`GitFlow.log`), SelectiveStash 13 pass (`SelectiveStash-final.log`), Workspace 7 pass (`Workspace.log`). Усі назви журналів мають префікс `/tmp/git-manager-revision5-`. Початкові failures: Qt proxy drop використовував fixture coordinates -1/0 замість -1/-1; Flow UI підтверджував done(Yes) замість actual button click; native apply --index поверх unrelated partial dirty state не підтримується — roundtrip тепер у clean sibling зі збереженими exact assertions оригінальних bytes. Зміст stash/його index parent підтверджений до apply. Наявні заповнені Main/History, групи, Flow compact/advanced та фінальний navigation screenshot у `build/verification/revision5/` переглянуті. Повний CTest не повторювався.

Початкова **Alpha 1** (`0.2.0-alpha.1`, Ubuntu `0.2.0~alpha.1`) зафіксована в `e242cae0`, дзеркальні scrollbars/номери та ширина назви diff — у `db56f9cc` (revision 1). Поточний завершений етап коду — **Ubuntu revision 5**, `0.2.0~alpha.1-5`. Нові репорти вести в [BACKLOG.md](BACKLOG.md), не перериваючи поточний етап; користувач дозволив делегування, збірки координуються централізовано.

## Зафіксований стан

- Гілка: `feature/smartgit-workspace`. Index Editor і metadata refresh зафіксовані в `63621f81` — `feat: add independent index editing and refresh external Git changes`.
- Revision 4: `3f9d8a4b` — контекстний Git Flow Start/Integrate/Finish/Recovery; `f1a05451` — filtered commit graph і grouped roots для Merge/Rebase, явні merge modes; `b86a9bfc` — ordered Sync, Pull/Apply dropdown, окремий Pop та Fetch More; `1f30a403` — напрямки/видалення block actions і рівні нерухомі половини diff.
- Revision 3: Stage/Unstage окремих логічних блоків у side-by-side, асинхронна перевірка canonical snapshot, EOF mapping, guards clean filters/Working/index/HEAD; інші blocks/files і робочі bytes зберігаються. Split-index filter lookup використовує тільки приватну розгорнуту копію, справжній index незмінний після load.
- Local → Undo Last Commit… (`Ctrl+Alt+R`) скасовує неопублікований локальний коміт зі збереженням Working/untracked і очищенням staging. Попередній staging зберігається standalone index backup, шлях у Details. Cancel, first commit→unborn, merge→first parent, linked worktree перевірені; stale/locks/pending/conflicts/corrupt/published/detached/shallow boundary відхиляються.
- Revision 2: усі stash newest-first, preview/Apply/Pop/Drop за OID із безпечним підтвердженням Drop; selection переживає refresh/Main↔History. Local використовує реальні selected-file дії, Options перенесено в Edit, верхній Tools прибрано. Persistent branch expander прихований/вимкнений.
- Виправлено хибне накладання довгих diff blocks: native geometry запитується для обох кінців span, кольори replacement/surplus узгоджені з текстом. Нові регресії самодостатні, тимчасові absolute fixtures прибрані.
- Compact Mode у ПКМ toolbar використовує наявний persisted textBelowIcons. External Tools із revision 5 — незалежні Diff/Merge, лише доступні presets, radio/inline args і Use custom; старі custom templates збережені. Безумовний credentials modal прибрано.
- Launcher shortcut: default `gm`, один рядок у General, лише Apply встановлює та зберігає; сторонні файли не перезаписуються. Окремої Terminal/Command Line вкладки немає; legacy page index перенаправлено в General. Plugins лишається на своєму місці за вказівкою користувача.
- Попередні завершені етапи: єдине дерево branches/remotes/tags із наскрізним фільтром (`ca0dcc19`); компактний diff без штучних порожніх рядків і захищений відкат окремого блока working tree (`7d8adbfd`).
- Index Editor уже реалізований, а не відкладений: вибрати файл → **Repository → Index Editor…**. HEAD read-only, Index і Working Tree редагуються та зберігаються незалежно; є перенесення блоків/рядків, Undo, захист від зовнішніх змін. Вхід також через контекстне меню файла або конфігуровану команду toolbar.
- Виправлено застарілі `M` після зовнішнього коміту: окремий watcher Git metadata, підтримка linked worktrees, збереження clean Working Tree row без автоматичного вибору історичного коміту.
- Згадка про повну генерацію Codex міститься в README; AI-generated коментарі прибрані з коду. AI-позначок у повідомлення комітів не додавати.
- Поточна реалізація й обмеження описані в [SMARTGIT-PARITY.md](SMARTGIT-PARITY.md), технічні деталі — у [DEVELOPMENT.md](DEVELOPMENT.md).

## Пакет для користувача

Останній готовий пакет: [**Git Manager Alpha 1, revision 9** — `git-manager_0.2.0~alpha.1-9_amd64.deb`](../build/packages/git-manager_0.2.0~alpha.1-9_amd64.deb), Ubuntu 26.04 amd64. Містить desktop launcher та git-flow-next 2.1.0. Після встановлення повністю перезапустити застосунок.

SHA-256: `5fb8043cd8fde55bf80bee9275d35fa198614698d02dab43fb4497285e27e3d3`.

Артефакти `build/` і локальні журнали не зберігаються в Git. `.16` не створювався: після `.15` користувач замовив Alpha 1.

## Перевірки Alpha 1 revision 5

- Докази груп/Flow/stash/Index Editor наведені вище. Фінальні `gittyup`, BranchNaming і ExternalTools targets зібрані: `/tmp/git-manager-revision5-delivery-build.log`; фінальна компактна висота External Tools — `/tmp/git-manager-revision5-compact-tools-build.log`.
- BranchNaming 6 pass, ExternalToolsDialog 6 pass; після косметичного зменшення висоти повторений лише screenshot slot — 3 pass. Журнали `/tmp/git-manager-revision5-{BranchNaming-final,external_tools_dialog-final,external-compact}.log`. BranchNaming перевіряє General save/reopen, cursor, кінцеву Git validation, реальні New/Rename/Flow Start. External Tools перевіряє found/current radios, незалежність Diff/Merge, exact native argv після args edit/reopen/revert, збереження custom/shell/dotted IDs і built-in fallback. Скріншоти переглянуті.
- Перша доставка не зібрала External Tools через QDir + string; виправлено на filePath до успішної фінальної збірки. Це не вимагало зміни поведінки або послаблення тестів. Повний CTest не повторювався.
- Пакет пройшов launcher/runtime/licenses/Flow та справжній чотирисекундний запуск; apt simulation оновила встановлену revision 4 до revision 5. Журнали `/tmp/git-manager-alpha1-revision5-{package,verification}.log`. Відтворення: `bash scripts/dev.sh package '0.2.0~alpha.1-5'`. Файл і готові сценарії надані користувачеві одразу після перевірки.
- Новий screenshot `212329` збережений у `.reference`, inventory оновлено. Проєктний skill доповнений перевіреними selective-stash і queued-navigation прийомами. Жодного push не виконувалося; ціль активна до виконання parity та схвалення користувача.

## Перевірки Alpha 1 revision 4 (історія)

- Actual target `gittyup` і змінені test targets зібрані централізовано після freeze агентів. Фінальні build logs: `/tmp/git-manager-revision4-{remote-fix-build-final,diff-build}.log`.
- FlowToolbar — 9 pass, після UI-уточнень routing ще 3 pass; Full/Light, literal custom prefixes, parent-ahead Integrate, Finish та detached recovery. CommitGraphPicker — 5 pass: async paging/deep target, roots/tracking/filter, незмінність repository config. MergeTarget — 9 pass: шість merge/rebase режимів на реальних Git fixtures, Cancel/stale; після інтеграції повторно 9 pass.
- RemoteActions — 8 pass (4 successful Sync + 2 submodule сценарії), 7 pass (4 failure guards + pinned-menu/stash OID), 3 pass (actual depth/unshallow через локальний git daemon). Журнали `/tmp/git-manager-revision4-{remote-success,remote-guards,shallow-final}.log`. Мережевий тест запускався з дозволеним localhost listener, без зовнішнього сервера. Початкові failures mutable remote URL guard/startup autofetch fixture виправлені без послаблення assertions.
- SideBySideDiff — 44 pass, цільовий Workspace — 9 pass. Stage/Unstage/Discard × insertion/deletion/replacement, placement біля target span, cursor/drag/equal halves, actual blob/WT preservation і Main/History. Журнали `/tmp/git-manager-revision4-{side-final,workspace-final,merge-integration}.log`. Повний CTest не повторювався.
- Переглянуті screenshots у `build/verification/revision4/`: Main/History, context Flow/menus, graph roots і Merge, block actions. Inventory референсів оновлено; оригінали збережено. B009–B012 завершені; загальна ціль ще потребує решти parity та особистого схвалення користувача.
- Пакет пройшов launcher/runtime/licenses/Flow та справжній чотирисекундний запуск; apt simulation оновила встановлену revision 3 до revision 4. Журнали `/tmp/git-manager-alpha1-revision4-{package,verification}.log`. Відтворення: `bash scripts/dev.sh package '0.2.0~alpha.1-4'`. Користувачеві надано файл і готові сценарії; схвалення ще немає. Жодного push не виконувалося.

## Перевірки Alpha 1 revision 3 (історія)

- Зібрано actual target `gittyup` та змінені test targets. Фінальні журнали `/tmp/git-manager-revision3-{final-build,split-build-final,index-build}.log`. Новий Undo test target після CMake reconfigure збирався окремим свіжим invocation; попередню збірку перед цим завершено.
- IndexEditorState — 16 pass, UndoLastCommit — 17 pass, SideBySideDiff — 34 pass, цільовий Workspace — 9 pass. Журнали `/tmp/git-manager-revision3-{index-final,undo-final,diff,workspace-final}.log`. Перевірені точні blob/WT bytes, CRLF/BOM/EOF, mode/flags, split index, незалежні чужі staged entries, stale/locks/filters та UI Cancel/Accept. Повний CTest не повторювався.
- Перший IndexEditor run виявив неправильний порядок fixture chmod; це виправлено без послаблення assertions. Потім підтверджено реальну libgit2 split-index filter помилку й додано вузький fallback. Всі 16 перевірок після нього пройшли. Перший screenshot run не мав output directory; після його створення весь цільовий Workspace пройшов, production для цього не змінювався.
- Переглянуті `build/verification/revision3/{main,history,stage-block-workspace,unstage-block-workspace}.png`: 4/3 секції, navigation, controls і read-only History збережені.
- Пакет пройшов launcher/runtime/licenses/Flow та справжній чотирисекундний запуск; apt simulation оновила встановлену revision 2 до revision 3. Журнали `/tmp/git-manager-alpha1-revision3-{package,verification}.log`. Відтворення: `bash scripts/dev.sh package '0.2.0~alpha.1-3'`.
- Нові сім референсів переглянуті, inventory — `build/verification/reference-inventory.txt`. Наступні B009–B011: контекстний Git Flow, Apply/Sync/Fetch dropdown, Merge/Rebase graph picker і Select Branches. Поточний етап не переривався. AGENTS і локальний git-manager-dev skill доповнені перевіреними прийомами.
- Жодного push не виконувалося. Загальна ціль активна до особистого схвалення користувачем.

## Перевірки Alpha 1 revision 2 (історія)

- Збірка app/helpers/змінених test targets пройшла: `/tmp/git-manager-delivery-build.log`. SideBySideDiff — 29 pass, SettingsDialog — 7 pass, цільовий Workspace — 8 pass, ExternalToolsDialog — 5 pass. Журнали `/tmp/git-manager-delivery-{diff,settings,workspace,external}.log`.
- Перевірені реальні temp-repo stash mutations, зміна нумерації під час підтвердження, missing/cancel, вибір старішого stash, Local stage/unstage без зміни сусіднього staging, branch header, Main/History та toolbar persistence. Shortcut Apply перевірено на temp symlink без системного встановлення; draft/сторонній файл не змінюються. External tool argv перевірено на dummy executable.
- Скриншоти `build/verification/stage-final/`: Main/History зі stash, local-menu, settings-credentials, External Tools і точний overlay-source-177 переглянуті. Повний набір CTest не повторювався.
- Пакет перевірено launcher/runtime/licenses/Flow та справжнім чотирисекундним запуском. Apt simulation успішно оновила встановлену revision 1 до revision 2. Журнали `/tmp/git-manager-alpha1-revision2-{package,verification}.log`. Безпосередньо в `.deb` перевірено default alias `gm` у terminal.lua.
- Відтворення: `bash scripts/dev.sh package '0.2.0~alpha.1-2'`. Жодного push не виконувалося. Загальна ціль лишається активною до особистого схвалення користувачем.

## Перевірки Alpha 1 revision 1 (історія)

- Верифікація `/tmp/git-manager-alpha1-revision1-verification.log`: packaged binary працював 4 секунди, launcher/runtime/licenses/Flow пройшли перевірку, apt simulation успішно оновила встановлену `0.2.0~alpha.1` до `0.2.0~alpha.1-1`.
- Збірка й пакування: `/tmp/git-manager-alpha1-revision1-package.log`. Відтворення: `bash scripts/dev.sh package '0.2.0~alpha.1-1'`.
- Цільові перевірки diff і Workspace та зображення наведені в розділі «Виконано після відновлення» нижче.

## Перевірки початкової Alpha 1

- Реальна збірка application/indexer/relauncher успішна. `--version` у розпакованому пакеті: `Git Manager 0.2.0-alpha.1`; заголовок вікна позначає Alpha 1.
- Верифікатор перевірив launcher/icons/licenses/runtime/engine, справжній packaged binary працював 4 секунди; apt simulation встановлення успішна. Журнали: `/tmp/git-manager-alpha1-package.log`, `/tmp/git-manager-alpha1-verification.log`.
- Через `dpkg --compare-versions` підтверджено: `.15 < 0.2.0~alpha.1 < 0.2.0`. Під час симуляції Alpha 1 попередній пакет уже не був установлений, тому вона перевіряла встановлення, а не фактичне оновлення.
- `bash -n scripts/package-ubuntu.sh` та `git diff --check` пройшли. Функціональні тести не повторювалися: змінилися лише версія, пакування й документація; перевірки коду `.15` наведені нижче.

## Фактично виконані перевірки етапу .15

- IndexEditorState: 10 pass, без failures; точні staged/working bytes, незалежні saves, Git clean filters, CRLF/EOF, mode/flags, новіший staging інших файлів, stale/lock, odd paths, split index, linked worktree, unborn HEAD. Журнал: `/tmp/git-manager-index-editor-backend-final.log`.
- Цільовий Workspace-прогін: 7 pass; UI saves/cancel/error та автоматичне оновлення після зовнішніх комітів/refs. Журнал: `/tmp/git-manager-index-editor-ui-final.log`. Після останньої правки підписів повторені UI-перевірки: 4 pass, `/tmp/git-manager-index-editor-delivery-tests.log`.
- RepoViewAutoRefresh пройшов перевірку відсутності циклу refresh: `/tmp/git-manager-index-editor-refresh-final.log`.
- Скриншот Index Editor переглянутий: `build/verification/index-editor.png`.
- Пакет .15 перевірено: launcher/icons/licenses/runtime/engine, справжній packaged binary працював 4 секунди, apt simulation оновлення .14 → .15 успішна. Журнал: `/tmp/git-manager-preview15-verification.log`.
- Повний набір тестів на .15 повторно не запускався. Для цього завершення з документацією нових тестів не потрібно.

## Виконано після відновлення

1. Назва файла в toolbar отримує потрібну ширину до 480 px замість попередніх 180 px. Якщо місця недостатньо, скорочується посередині; повний шлях залишається в tooltip. `src/ui/DoubleTreeWidget.cpp`.
2. Дзеркальні тонкі scrollbars та номери рядків за `.reference/Screenshot_20261022_170949.png`: `scroll → numbers → old code | new code → numbers → scroll`. Видимі зовнішні вертикальні QScrollBar 8 px синхронізовані з native scroll model; код і горизонтальна прокрутка лишаються LTR. `src/ui/DiffEditor.*`, `src/ui/SideBySideDiff.cpp`.
3. Вирівнювання меж панелей користувач **скасував**. Не змінювати їх за скриншотом 170245: там місце для номерів рядків.

Цільові перевірки: SideBySideDiff — 7 pass, Workspace — 4 pass. Перевірені зовнішня вертикальна навігація, горизонтальний offset довгого рядка, точні source bytes, вставка/видалення, folds/search, кнопки відкату, Main/History, staged/unstaged/historical content і два репозиторії. Журнали: `/tmp/git-manager-outer-diff-tests.log`, `/tmp/git-manager-outer-workspace-tests.log`. Переглянуті зображення в `build/verification/outer-diff/`. Повний набір не повторювався.

У пакуванні Alpha 1 реалізовано збірку target `gittyup` замість default build: він залежить від `gittyup-indexer` та `gittyup-relauncher`, тому всі executable актуальні без зайвого збирання тестів. `git-manager` є лише OUTPUT_NAME. Версія `.deb` тепер походить із генерованого `DebianVersion.txt`, без автоматичного preview-суфікса.

Подальший функціональний залишок після revision 6: явне видалення index entry у редакторі, cleanup UX та розширені операції з історією. Для Remote залишаються Set Depth наявного репозиторію, subtree та реальні SSH/HTTPS credentials; для graph picker — вимірювання startup на дуже багатьох refs. UI відновлення Undo backup ще немає; сам backup читається стандартним Git. Overview головного diff, Local rename/line endings/reset modes та initial clone depth уже реалізовані й перевірені вище. Повний перелік — у parity-документі; ціль не звужувати до завершеного етапу.

Референс Local `111226` доводить наявність Move or Rename / Fix Line-Endings / Reset / Reset Advanced, але не точну семантику двох reset пунктів. У revision 6 є один явний Reset… із graph target та Soft/Mixed/Hard; не заявляти окрему перевірену еквівалентність Reset Advanced. Temp-repo exact HEAD/index/Working, locks/stale/Cancel та file operations перевірені вище.

## Постійні обмеження

- Спілкування українською. Не пушити без нової вказівки; upstream не додавати як push remote.
- Git-записи перевіряти на тимчасових репозиторіях. Цей checkout дозволений як read-only fixture для профілювання навігації.
- Discover виключений. Наповнення локалізації поза ціллю; розширюваний реєстр en/uk зберегти.
- Уникати Python без потреби. Тести — цільові для зміненої поведінки, Git-записів і ризику втрати даних.
- Перед роботою читати AGENTS.md та skill `git-manager-dev`. Зелений тест або готовий пакет не замінюють схвалення користувача.
