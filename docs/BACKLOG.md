# Вхідні репорти

Користувач схвалив реалізацію поточного етапу 2026-10-24 і визначив фінальну версію **0.9.0**. Незавершені записи нижче залишаються для наступних цілей; перед закриттям цього етапу потрібен справний GitHub Actions workflow. Історичні згадки 0.3 та Alpha збережені як історія, а не чинний номер релізу.

Нові репорти користувача записувати сюди, не перериваючи поточний етап. Брати їх після завершення етапу; терміново перемикатися лише за явною вказівкою користувача.

Завершений етап: усі stash у дереві й погоджені B001–B007; доставлено Alpha 1 revision 2. Користувач окремо дозволив паралельну роботу субагентів. Збірки, перевірки та пакування координуються централізовано, без одночасного запису кількох збірок у `build/release`. Загальна ціль лишається активною; завершення цих пунктів не є схваленням усього продукту.

Етап після `83f81023` завершений у Alpha 1 revision 3: частковий Stage/Unstage блоків безпосередньо в side-by-side та B008 Undo Last Commit. Збереження решти staging, working bytes і staging інших файлів підтверджене цільовими temp-repo перевірками. Display patch не використовується для запису index.

Під час етапу користувач явно пріоритезував B008 — Undo Last Commit. Його реалізовано третім субагентом паралельно зі Stage/Unstage. Пакет `build/packages/git-manager_0.2.0~alpha.1-3_amd64.deb` пройшов runtime/launcher/engine та simulated apt upgrade revision 2→3. На цьому етапі нові B009–B011 були додані в чергу; їх завершення описане нижче. Весь продукт ще не схвалений користувачем.

Пакет `build/packages/git-manager_0.2.0~alpha.1-2_amd64.deb` пройшов runtime/launcher/engine та simulated apt upgrade revision 1→2. Усі B001–B007 увійшли до цього пакета.

Етап B009–B012 після `38c6571d` завершений окремими комітами: Flow `3f9d8a4b`, граф Merge/Rebase `f1a05451`, remote workflow `b86a9bfc`, block actions `1f30a403`. Загальний пакет revision 4 пройшов runtime/launcher/engine і simulated apt upgrade 3→4; наданий користувачеві для перевірки. Усі записи перевіряються лише на тимчасових repositories/local bare remotes. Загальна ціль ще не схвалена.

Етап після `cf33e42c` завершений: групи/пошук репозиторіїв `673a5bdc`, Flow finish options/recovery `a64b9782`, вибірковий stash і rename за OID `f95311ad`, three-way Index Editor navigation/overview `47d0af65`. RepositoryGroups 4 pass, IndexEditorNavigation 5 pass + фінальний screenshot slot 3 pass, FlowFinishOptions 9 pass (решта) + 3 pass (виправлений UI fixture), legacy GitFlow 14 pass, SelectiveStash 13 pass, цільовий Workspace 7 pass. Код і screenshots перевірені; B013–B014 також завершені й включені до перевіреної revision 5. Фінальна версія повного гола — 0.3 за уточненням користувача. Типові Flow-параметри підтверджуються локальною документацією pinned engine; окремого референсу finish options немає.

## B013 — Простий вибір зовнішнього Diff/Merge

- Репорт: `.reference/Screenshot_20261022_212329.png`, revision 4. Detected Tools показує не встановлені/недоступні програми, які не можна вибрати. Нижня частина з Use for Diff / Advanced / User Defined Tools лишається надто складною.
- Вимога: показувати доступні програми; зліва radio для поточного інструмента, arguments редагуються безпосередньо в кожному рядку. Власна команда вмикається явним checkbox `Use custom` / `Allow custom`. Не зберігати поточну складну нижню конфігурацію. Потреба стосується окремих Diff і Merge (раніше було два поля).
- Статус: реалізовано й перевірено, `8de56c34`. Окремі Diff/Merge, тільки found presets, radio і inline args, Use custom та збережені definitions без Advanced/Add/Remove; відкриття діалогу не змінює конфіг, native *.tool/*.cmd та shell flags збережені, колізії назв не стирають custom. Settings оновлює обидва selections. ExternalToolsDialog 6 pass, після зменшення порожнього простору screenshot slot 3 pass; `/tmp/git-manager-revision5-{external_tools_dialog-final,external-compact}.log`, screenshot переглянутий. Включено до перевіреного пакета revision 5.

## B014 — Заміна пробілів у назвах гілок

- Пряме побажання користувача: опція в конфігурації для заміни пробілів заданим символом при іменуванні гілки, як у SmartGit.
- Реалізувати явне вмикання й налаштовуваний replacement (типовий приклад `-`); охопити звичайне створення/перейменування гілок і Git Flow. Залишити кінцеву перевірку коректності Git ref, не змінювати вже наявні гілки або префікси приховано.
- Статус: реалізовано й перевірено, `cc5167b0`. General checkbox + replacement, default off/`-`; helper змінює видимий input зі збереженням cursor, New/Rename та Flow Start, кінцева Git ref validation. Existing refs/Flow prefixes не змінюються. BranchNaming 6 pass із реальними create/rename/Flow Start на temp repos; `/tmp/git-manager-revision5-BranchNaming-final.log`. Скриншоти General та назви переглянуті. Включено до перевіреного пакета revision 5.

## B001 — Некоректне жовте накладання в side-by-side diff

- Статус: виправлено, перевірено, включено до revision 2.
- Репорт: «накладений жовтий діф некоректний. як він може бути там взагалі».
- Референс: `.reference/Screenshot_20261022_192944.png`, Alpha 1 revision 1, порівняння `DiffEditor.cpp`.
- Потрібно перевірити межі жовтого зміненого блока й центрального з’єднання при згорнутому контексті та прокрутці. Причина ще не встановлена.
- Попередня діагностика: простий випадок двох змін поза viewport не відтворив проблему. Тимчасовий патч тесту — `/tmp/git-manager-overlay-investigation.patch`, журнал — `/tmp/git-manager-overlay-tests.log`; ці файли не є частиною Git і не доводять виправлення.
- Відтворений дефект: нерівна заміна має amber лише для парних рядків, green/red для надлишкових вставок/видалень, але центральне з’єднання та рамка були amber для всього блока. Самодостатній regression тест відтворив обидва напрямки; `/tmp/git-manager-overlay-diagnostic-run.log`. Зміна кольорових spans не має змінювати логічні блоки навігації/відкату.
- Результат: окрім кольорів, підтверджено обмеження native offscreen geometry. Кінець span тепер обчислюється окремим `rowY(first + count)`, а не додаванням висоти до обмеженої координати початку. `/tmp/git-manager-stage-final-diff-tests.log`: 30 pass з тимчасовою діагностикою; точний screenshot `build/verification/stage-final/overlay-source-177.png` переглянуто, хвіст зник. Тимчасовий тест прибрано, лишено самодостатні insertion/deletion regressions.

## B002 — Незрозуміле попередження про credential store

- Статус: реалізовано, перевірено, включено до revision 2.
- Референс: `.reference/Screenshot_20261022_193305.png`.
- Зараз діалог `No credential store set` пропонує лише OK і не пояснює користь налаштування.
- Вимога користувача: якщо попередження потрібне, пояснити його й вести прямо до місця налаштування; якщо зайве — прибрати.
- Готовність: перевірити тригер (зокрема SSH проти HTTPS), залишити діалог лише за потреби й перевірити перехід до потрібної сторінки або відсутність зайвого діалогу.
- Результат: безумовний modal під час відкриття Settings прибрано; optional helper пояснено поруч із налаштуванням, SSH keys/agent працюють без нього. Відкриття/refresh не змінює Git config. `SettingsDialog`: 6 pass, `/tmp/git-manager-credential-tests.log`.

## B003 — Активація знайдених External Diff / Merge

- Статус: реалізовано, перевірено, включено до revision 2.
- Користувач залишає External Diff/Merge як можливість, але просить спростити їх конфігурацію.
- Зараз є список Detected, проте користувачу доводиться вручну вводити команди.
- Вимога: вибрати знайдений інструмент і активувати для diff або merge; автоматично підставити готову команду й аргументи. Ручне редагування залишити для власних команд.
- Готовність: налаштування справді зберігаються, відновлюються після повторного відкриття та використовуються механізмом запуску; інструмент не вважається підтриманим лише через показ назви.
- Діагностика: рядки Detected не мають `ItemIsSelectable`; після закриття діалогу Settings може перезаписати новий вибір попереднім. Перевірити обидва переходи стану, не лише вигляд кнопок.
- Результат: Use for Diff/Merge активує preset через `diff.tool`/`merge.tool`; custom commands збережені в Advanced, Tools settings перечитує фактичний вибір після закриття діалогу. `external_tools_dialog`: 5 pass; перевірено аргументи dummy executable, reopen та custom override, `/tmp/git-manager-external-tools-tests.log`.

## B004 — Пріоритетне меню Local, прибрати Tools

- Статус: пріоритетний етап реалізований, перевірений, включений до revision 2.
- Користувач просить реалізувати меню Local із референсу; Tools з одним пунктом не потрібне.
- Перевірити єдину команду Tools: перенести до відповідного меню або прибрати дубль, якщо вона вже є деінде; потім прибрати саме меню Tools.
- Готовність: Local містить доречні доступні команди для робочих файлів, а перенесена команда Tools залишається доступною без дублювання; дія й disabled states відповідають поточному репозиторію/вибору.
- Результат: реальні файлові дії зі штатного FileContextMenu, Options у Edit, верхнього Tools немає. Selected-file stage/unstage зберігає staged bytes сусіднього файла, discard скасовується, Ignore/flags доступні; перевірено порядок Remote→Local→Branch. `/tmp/git-manager-stage-final-workspace-tests.log`: 8 pass, `local-menu.png` переглянуто. Rename/reset/fix-line-endings та інші ще не реалізовані частини Local лишаються в parity.

## B005 — Compact Mode у меню toolbar

- Статус: реалізовано, збірка й наявні toolbar persistence перевірки пройшли; включено до revision 2.
- Вимога: у меню ПКМ поруч із Configure Toolbar додати checkable Compact Mode, який прибирає підписи під кнопками.
- Готовність: перемикання діє одразу, зберігається після повторного відкриття; склад, порядок команд і spacers не змінюються, назви лишаються в tooltip.

## B006 — Прибрати кнопку згортання постійної панелі гілок

- Статус: реалізовано, перевірено, включено до revision 2.
- Референс: `.reference/codex-clipboard-fPhajP.png`, стрілка в заголовку Branch праворуч.
- Користувач не бачить користі кнопки; вона ховає вміст і ламає відображення. Прибрати її з постійної панелі.
- Готовність: дерево завжди відкрите в persistent навігації; натискання заголовка також не повинно приховано згортати його. Popup/dropdown-вибір refs у діалогах залишається працездатним.
- Результат: persistent expander прихований і вимкнений; клік заголовка не згортає дерево, popup лишається плоским і працездатним. Перевірено в наявному `branchFoldersFilterAndCheckoutRealReferences`, журнал Workspace вище.

## B007 — Коротка команда gm одним рядком у General

- Статус: реалізовано, перевірено й включено до revision 2.
- Старе `ga` — успадкований launcher alias GitAhead. Нове стандартне ім’я — `gm`; штатна команда пакета `git-manager` зберігається.
- Окрема вкладка Terminal/Command Line зайва. Перенести ім’я/шлях команди й Apply в один рядок General; коротке пояснення — в tooltip.
- Введення тексту не застосовує конфігурацію. Apply має зберегти її й створити shortcut із перевіркою фактичного результату; сторонній файл не перезаписувати. Уже збережені власні name/path не мігрувати примусово.
- Сторінку Plugins користувач вирішив залишити в конфігурації як є; її не ховати й не переносити.
- Результат: один рядок General; default `gm` підтверджений безпосередньо в пакеті. `SettingsDialog`: 7 pass, включно з реальним temp shortcut Apply, незмінністю draft/settings до Apply і захистом стороннього файла; `/tmp/git-manager-delivery-settings.log`.

## B008 — Undo Last Commit у Local

- Статус: реалізовано, перевірено, включено до revision 3.
- Семантика користувача: скасувати останній локальний коміт, додати його зміни до поточних незакомічених змін.
- Робочі файли й untracked bytes залишаються незмінними; HEAD переходить до попереднього коміту, index відповідає новому HEAD, staging очищується. Правки, наявні лише в index і вже відсутні у Working, зберігаються в окремому standalone index backup; не обіцяти, що вони буквально стануть unstaged без зміни Working. Це має бути явно описано в підтвердженні.
- Зберегти захист від stale HEAD/branch/index, блокувань і незавершених Git-операцій. Remote не змінювати. Поведінка першого/merge-коміту, detached HEAD і відомого опублікованого коміту має бути явною.
- Готовність: реальні temp-repo перевірки HEAD/index та byte-exact working/untracked content, наявні staged/dirty changes, stale/lock/cancel/error; доступна команда Local з актуальними enabled states й оновленням панелей.
- Результат: UndoLastCommit 17 pass, включно зі standalone recovery для staging, split index, initial/merge/linked worktree, Cancel/Accept та shallow boundary. `/tmp/git-manager-revision3-undo-final.log`; деталі в HANDOFF/DEVELOPMENT.

## B009 — Контекстний Git Flow у toolbar

- Нові референси: `.reference/Screenshot_20261022_200729.png`, `Screenshot_20261022_201158.png`.
- Видима вимога з анотації: основна дія кнопки залежить від поточної гілки й Flow-контексту; без активної feature пропонується Start, для feature — Finish. У меню показані Start Feature / Integrate Develop / Finish Feature / Configure. Точну матрицю Integrate/Finish для основних гілок не вважати доведеною лише цим скріном.
- Не підміняти перевірену Full/Light engine-логіку припущенням зі скріна: окремо визначити доступність дій для кожного preset, release/hotfix/support і pending recovery.
- Статус: реалізовано й перевірено, окремий коміт `3f9d8a4b`. FlowToolbar — 9 pass; після UI-уточнень routing повторно 3 pass. Full/Light, custom prefix, parent-ahead update, finish, інші topics та recovery пройшли. Включено до перевіреного пакета revision 4.

## B010 — Dropdown Apply / Sync / Fetch

- Нові референси: `.reference/Screenshot_20261022_200813.png`, `Screenshot_20261022_200835.png`, `Screenshot_20261022_200849.png`.
- Apply показує список stash; Sync дає вибрати Push then Pull або Pull then Push; dropdown Pull містить Fetch / Fetch All / Fetch More.
- Скріни підтверджують склад і вигляд команд, не точну поведінку Sync/Fetch More. Узгодити її з реальними Git-сценаріями; не запускати наступну мережеву дію після помилки попередньої.
- Статус: реалізовано й перевірено, окремий коміт `b86a9bfc`. Фінальні RemoteActions: 8 pass (4 успішних Sync + 2 submodule сценарії), 7 pass (4 failure guards + pinned-menu/OID), 3 pass (реальний depth/unshallow). Журнали `/tmp/git-manager-revision4-{remote-success,remote-guards,shallow-final}.log`. Перший прогін відтворив startup autofetch race у фікстурах і mutable remote URL guard; виправлено без послаблення assertions. Включено до перевіреного пакета revision 4.

## B011 — Граф і вибір видимих гілок у Merge / Rebase

- Нові референси: `.reference/Screenshot_20261022_201001.png`, `Screenshot_20261022_201116.png`.
- Вибір коміту/гілки через граф із фільтром; окремий Select Branches із групами refs, множинним вибором і Include tracked remote branches.
- Merge показує Create Merge-Commit / Merge to Working Tree / Squash-Merge. Rebase має вибір commit target. Семантику підтвердити окремими тимчасовими Git-фікстурами.
- Статус: реалізовано й перевірено, окремий коміт `f1a05451`. CommitGraphPicker — 5 pass, MergeTarget — 9 pass; реальні target/parents/index/WT, deep selection, ff-кандидати, Cancel/stale та screenshots перевірені. Включено до перевіреного пакета revision 4.

## B012 — Зрозумілі напрямки block actions і звичайний курсор diff

- Репорт: `.reference/Screenshot_20261022_203217.png`, revision 3. Кнопки виглядають усі зліва й спрямованими вліво, хоча очікується відмінність між передачею вправо/вліво та відкатом `×`.
- Перевірити кожний тип блока й порівняння, походження/призначення Stage/Unstage/Discard, доступність і розташування кнопок. Не міняти тільки glyph без правильної семантики дії.
- На всьому центральному полі в користувача resize cursor. Він просить прибрати перетягування цієї межі, зберегти рівні колонки та звичайний arrow cursor на полі / pointer над кнопками.
- Статус: реалізовано й перевірено. SideBySideDiff — 44 pass, включно з 9 комбінаціями Stage/Unstage/Discard × insertion/deletion/replacement та equal-width/cursor/drag. Цільовий Workspace — 9 pass, MergeTarget після інтеграції — 9 pass. Журнали `/tmp/git-manager-revision4-{side-final,workspace-final,merge-integration}.log`; screenshots дій і Main/History переглянуті. Повний CTest не повторювався.
- Узгоджена семантика: Stage — у лівий Index (← або × для видалення), Unstage — у правий Index (→ або × для зняття staged addition), Discard — у правий Working (→ або × для вставки без source). Висота кнопок відповідає target span/boundary; назви/tooltip пояснюють реальну дію. Git operation і logical block IDs не змінювати.

## B015 — Чернетка повідомлення після Undo Last Commit

- Прямий репорт: після Undo Last Commit наступний Commit має пропонувати повідомлення скасованого коміту. Screenshot `.reference/codex-clipboard-yT6EP6.png`.
- Потрібно зберігати повідомлення лише після успішного Undo, відновлювати як редаговану чернетку в наступному Commit dialog; Cancel/error не змінюють draft. Врахувати вже наявний непорожній draft, не затерти його мовчки. Не використовувати message нового HEAD (це вже parent).
- Статус: реалізовано, перевірено: Undo draft UI — 4 pass (`/tmp/git-manager-revision6-undo-draft.log`), порожня й наявна чернетки, Cancel/failure, повне unicode-повідомлення original HEAD, явна заміна й Ctrl+Z. Увійшло до перевіреного пакета revision 6.

## B016 — Перший Push створює remote-гілку; помилка діалогом

- Прямий репорт: `.reference/codex-clipboard-DJ6Bt2.png`. Звичайний Push зупиняється на відсутньому upstream і дає приховані в Output підказки. Якщо remote ще не має поточної локальної гілки, перший Push має створювати її та налаштовувати tracking після успіху.
- Без автоматичного force; відмова сервера/non-fast-forward/credentials/transport errors мають показувати діалог із конкретною причиною й деталями, а не тільки Output. Не повідомляти успіх/не встановлювати tracking після failure. Якщо remote не налаштований, показати зрозумілий діалог із переходом до його конфігурації.
- Статус: реалізовано, PushWorkflow — 14 pass локальних сценаріїв + 3 pass реального server rejection із native result 0 (`/tmp/git-manager-revision6-push-{local,server}.log`). First push, configured remote без cached upstream, no-force rejection, transport/hook details, detached/bare, explicit tag/target, missingremote Configure та async branch/config guards перевірені. Включено в `ffbd54f6`, увійшло до перевіреного пакета revision 6.

## B017 — Tracking-позначка біля локальної гілки

- Побажання користувача: коротка inline-позначка на кшталт `development = origin` у дереві гілок. Screenshot `.reference/codex-clipboard-7pJfKK.png`.
- Показувати upstream/remote та стан синхронізації без відкриття властивостей; зберегти наявні Lucide icons, branch hierarchy і наскрізний фільтр. Точне значення непідписаних символів SmartGit ще не доведене скриншотом; уточнити за первинною документацією перед копіюванням семантики. Локально можна обчислювати точні equal/ahead/behind/diverged/missing states з refs без мережевих запитів.
- Статус: реалізовано, BranchTracking — 4 pass (`/tmp/git-manager-revision6-tracking.log`). Equal/ahead/behind/diverged/missing та counts; async read-only worker, generation/cancel, selection/filter/icons збережені. Увійшло до перевіреного пакета revision 6.

## B018 — Колір локальних неопублікованих комітів у графі

- Побажання користувача: кольором легко відрізняти локальні коміти від remote у графі, як у `.reference/codex-clipboard-YHFSs3.png`.
- Окрема візуальна ознака локально відомих unpublished commits (reachable local, not reachable known remote refs), узгоджена з поточною палітрою та selection, без втрати топології/refs. Не стверджувати live стан сервера без fetch; перевірити точне значення в документації SmartGit перед копіюванням. Обидві перспективи, main graph та graph picker не мають розходитися за семантикою.
- Статус: реалізовано й перевірено: CommitPublication — 3 pass (`/tmp/git-manager-revision6-publication-final.log`), pages/filter/Main/History/picker, known remote reachability та оновлення refs, exact index/config/Working bytes. Переглянуті screenshots; класифікація worker/cached/bounded, без обходу історії у paint. Включено в `ffbd54f6`, увійшло до перевіреного пакета revision 6.

## B019 — Меню Fetch на кнопці Fetch

- Пряма вказівка користувача: перенести dropdown із Pull на Fetch; прибрати пункт Fetch із dropdown, оскільки основна кнопка вже виконує цю дію. Залишити Fetch All і Fetch More….
- Статус: реалізовано. Меню на Fetch, тільки Fetch All / Fetch More…; Pull без меню. Default toolbar отримує Fetch, міграція стосується лише точного старого default; власний набір збережений. RemoteActions dropdown slot — 3 pass, Workspace toolbar migration/persistence — 3 pass (`/tmp/git-manager-revision6-fetch-menu.log`, `toolbar.log`). Увійшло до перевіреного пакета revision 6.

## B020 — Впізнавані образи команд SmartGit у стилі Lucide

- Користувачеві поточні іконки здаються незвичними й не завжди очевидними. Відтворити образи команд із референсів SmartGit у поточному єдиному монохромному стилі Lucide; почати з основного toolbar.
- Переглянути відповідні локальні референси й узгодити glyph із реальною командою. Власні SVG мають використовувати той самий stroke/viewBox/currentColor, світлу/темну палітру та disabled state. Наявну атрибуцію Lucide зберегти.
- Уточнення користувача: не змінювати всі іконки; користувач надасть конкретний список. До цього B020 очікує уточнення, SVG та mappings не змінювати.
- Остаточний список: Stage, Unstage, History Perspective, усі Git Flow (адаптивні стани й розширені дії), Rebase, Merge, Amend Commit. Інші іконки залишити.
- Оновлений пріоритет 2026-10-23: користувач попросив «посунь іконки вверх». B020 береться зараз паралельно з завершенням поточного Step/recovery етапу, перед дальніми функціональними прогалинами. Погоджений список не розширювати; інші SVG/mappings залишити.
- Реалізовано: 15 монохромних MIT SVG у стилі Lucide; Stage — document/check, Unstage — document/minus, graph/history, merge/rebase/amend та всі adaptive/menu/dialog Flow actions. CommandIcons **4 pass**, NativeHistoryRoutes **8**, Workspace Main/History + toolbar persistence **4**, FlowToolbar split routing **3**; нуль skips. Переглянуті Main/History, Flow та light/dark DPR sheets у `build/verification/revision10/`. Pixel assertions враховують лише 1-channel округлення Qt premultiplied antialiasing, як наявний palette test; production renderer не змінювався. Візуальне схвалення користувачем ще очікується.

## B021 — Прибрати Show Tree View

- Пряма вказівка користувача: прибрати команду Show Tree View та пов'язаний старий режим перегляду. Це View/Toggle Tree View і альтернативний single-tree renderer RepoView, не єдине дерево навігації branches/remotes/tags.
- Статус: завершено в `cf7b40a9`: команда/hotkey/toolbar ID, renderer mode та TreeWidget/ColumnView видалені. Старий toolbar ID очищується; основний DoubleTree, history path filter і навігація гілок збережені. Цільовий Workspace — 20 pass решти сценаріїв; окремий Commit dialog після виправлення obsolete provider-row assertion — 3 pass. Push UI після очищення — 5 pass. Main/History screenshots переглянуті. Журнали `/tmp/git-manager-revision6-final-{workspace,commit-dialog,push-ui}.log`.

## B022 — Видалення запису з Index Editor

- Функціональний залишок parity: явне Delete from Index створює чернетку відсутнього entry; лише Save Index записує staged deletion. Порожній staged файл і відсутній запис мають різну семантику.
- Working draft/save незалежні; transfers/manual edit відновлюють entry. Наявність entry має брати участь у native Undo/Redo, включно з порожнім файлом. Cancel/reload/lock/stale не втрачають drafts; стороннє staging й working bytes зберігаються.
- Статус: завершено в `d9928556`. IndexEditorDeletion — 12 pass (`/tmp/git-manager-revision7-index-deletion.log`), exact tracked/added/unborn/split/linked semantics, stale/lock guards, zero-byte vs deletion, native Undo/Redo і незалежні Working drafts. Review presence edge виправлено container undo tokens до перевірок.

## B023 — Відновлення saved staging після Undo

- Функціональний залишок parity: Local → Recover Saved Staging… показує backup поточного worktree, порівнює його з поточним Index і відновлює тільки явно вибрані записи.
- Старий backup містить повний pre-Undo index, а не тільки staged-only paths: UI має пояснювати це. Відновлення не записує Working/HEAD/refs, зберігає інше новіше staging та сам backup; підтримує видалення й standalone backup після split index.
- Статус: завершено в `e5107ecb`. UndoIndexRecovery — 17 pass, після виправлення selected count/ширини кнопки final UI slot — 3 pass (`/tmp/git-manager-revision7-{undo-recovery,recovery-ui-final}.log`). Exact selected/index/Working/refs/backup, новіше стороннє staging/flags, split/linked, deletions, stale/lock/missing/corrupt/missingblob/DF collision/nested-symref guard, Cancel/Restore перевірені. Screenshot переглянутий.

## B024 — Fetch More для гілок та окремий Set Depth

- Звірка з [первинною документацією SmartGit](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Repository/Managing-Remotes) виявила помилку попередньої інтерпретації: Fetch More вибирає додаткові remote branches (плюс optional unshallow), Set Depth окремо керує absolute depth. Старий Fetch More показував лише depth і не працював для повного narrow clone.
- Fetch More має read-only advertisement/Cancel, явний вибір heads, canonical remote-tracking destinations і додавання обраних mappings до майбутніх Fetch лише після успіху. Existing fetch configuration зберігається; remote URL і ordered mappings повторно звіряються під config lock.
- History operations не повинні рухати локальні гілки через custom configured destinations: вони використовують canonical mappings джерел refs/heads. Set Depth дозволяє deepen/shorten або unshallow. Fetch dropdown лишається з двома пунктами, як прямо просив користувач; Set Depth — у Remote і configurable toolbar.
- Статус: завершено в `e5107ecb`. RemoteHistory — 8 pass локальних сценаріїв і 3 actual loopback transport (`/tmp/git-manager-revision7-{remote-history-final,depth-transport-final}.log`). Read-only Cancel, вибір додаткової гілки, future Fetch, insteadOf, stale URL/mappings/configlock, failed network/symbolic destination, 2→5→3→complete, custom local destination invariants і close-active-query перевірені. Native passive updates виправлено transient remote, не лише зміною refspec labels. Screenshots Fetch More/Set Depth переглянуті.

## B025 — Послідовні конфлікти Git Flow finish

- Native git-flow-next 2.1.0 probe відтворив finish release/hotfix: перший conflict topic→production, другий production→development. Другий journal має currentStep=update_children/currentChildBranch; старий UI показував topic→production та обіцяв повний pre-operation rollback.
- Recovery source/target/strategy має походити з поточної фази journal. Abort другого кроку скасовує unfinished child update, зберігаючи вже завершені production merge/tag; UI має чесно це пояснювати. Durable options і локальні no-push/no-fetch guards лишаються чинними.
- Статус: завершено в `9e636380`. GitFlowSequentialRecovery — 6 pass без skips (`/tmp/git-manager-revision7-flow-sequential.log`): 4 release/hotfix × Continue/Abort-second, reopen UI/engine, durable flags, exact refs/content/tag і unchanged remote. Native probe та C++/UI перевірки пройшли; screenshots переглянуті.

## B026 — Native interactive rebase

- Branch / контекст коміту → Rebase Interactively From: повний вибраний діапазон oldest→HEAD, Pick/Reword/Edit/Squash/Fixup/Drop і перестановка. Root підтримується явно; merges flatten лише з підтвердженням, відомі published commits — з окремим підтвердженням. Не обрізати план мовчки.
- Native Git sequencer лишається джерелом стану. Reopen, Continue/Skip/Abort, staging конфліктів і Amend Paused Commit працюють через native Git, без автоматичного Push і без старого libgit2 rebase dispatcher. Користувацьке повідомлення — дані, а не виконуваний shell.
- Захист ignored bytes і shallow ancestry обов'язковий. Окремий Author editor, Split commit та quick shortcuts залишаються наступною роботою.
- Джерело поведінки: [SmartGit Rebase Interactive](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Branch/Rebase-Interactive).
- Результат: реалізовано. InteractiveRebase основний прогін 10 pass; final external native session slot 3 pass після fixture quoting fix. NativeHistoryRoutes 5 pass: Commit focus/native Continue/Abort, очікування завершення worker, збереження draft та явна undoable заміна operation message. Ignored/untracked/flags, shallow parent, missing manifest Abort та no-push invariants перевірені. Screenshots plan/recovery переглянуті; Author/Split залишаються відкритими.

## B027 — Bisect із відновленням сесії

- Branch → Bisect: вибір good/bad через граф, Mark Good/Bad/Skip, first bad або чесний ambiguous result, reopen, Reset до початкової гілки. Підтримати linked worktree й non-ancestor good/bad.
- Owned session використовує native `--no-checkout` + guarded checkout зі збереженням ignored/untracked bytes; після невдалого checkout доступний Retry. Зовнішні checkout-mode сесії теж відкриваються з guarded Reset.
- Джерела: [Git bisect](https://git-scm.com/docs/git-bisect), [SmartGit Bisect](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Bisect).
- Результат: реалізовано, BisectWorkflow 15 pass без skips. Реальні ancestor/non-ancestor, ambiguous skip, dirty/stale/locks/flags, ignored Retry, external session, linked-worktree Reset та UI Start/Cancel/reopen/Mark/Reset перевірені. Screenshot переглянутий; активна сесія позначена в головному вікні.

## B028 — Subtree Add/Pull/Split/Push

- Remote → Subtree: native Add/Pull у явну relative folder, optional new remote/local subtree branch, full/squash; Split із annotation/rejoin, fast-forward local branch; explicit no-force Push split commit до вибраної remote branch.
- Зберігати working/index поза дозволеною операцією, перевіряти snapshot повторно після confirmation, залишати native merge conflict для звичайного resolution/Abort. Discovery existing native trailers виконується асинхронно.
- Окрема subtree navigation category, root graph markers і точна SmartGit Reset semantics лишаються відкритими; не підміняти їх довільним destructive reset.
- Джерело: [SmartGit Subtrees](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Repository/Subtrees).
- Результат: core operations реалізовані, SubtreeWorkflow 7 pass без skips. Full/squash round trips на локальному bare remote, split index, annotation/rejoin, rejected no-force Push, retained Pull conflict, prefix/native BRE ambiguity, BISECT_START guard, linked worktree й Cancel перевірені. Screenshot Add переглянутий; навігація й Reset залишаються відкритими.

## B029 — Edit Author, Split Commit і швидкі дії історії

- Продовження B026 за [первинним описом SmartGit](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Branch/Rebase-Interactive): author вибраного історичного коміту; Modify із можливістю Step; Split із початковими змінами в Index, послідовними частинами й попередженням про відсутні частини перед фінальним Continue.
- Швидкі Modify/Split/Edit Message/Edit Author/Squash Selected мають заповнювати той самий перевірюваний native plan, без запису Git до Rebase. Старий squash-merge позначити однозначно, не плутати з об'єднанням комітів історії.
- Split має підтримати root без синтетичного зайвого коміту, reopen/Abort, збереження не пов'язаних bytes та явні Continue Anyway / Put Changes Into Index. Перевірки — тільки temp repositories.
- Статус: core-сценарії завершено; межі Step наведені нижче.
- Результат: core реалізовано в `89a9109d`, InteractiveRebase 24 pass без skips; HistoryActions 8, NativeHistoryRoutes 5. Author normal/empty/date, root/ordinary/linked Split, missing parts/Restore, interrupted preparation, Abort, Continue Anyway, native conflicts і Step перевірені. Step зберігає reviewed Reword/Squash/Fixup і явно відмовляє для цих наступних груп; загальна підтримка Step для них лишається відкритою. Виправлено успадкований date cutoff пошуку коміту, fixture лишилась із немонотонними датами. Увійшло до перевіреного пакета revision 9.
- Продовження R10: Step виконує Pick/Reword та Squash/Fixup groups із переглянутими messages, не губить Edit/Split/Author checkpoints; native conflicts/reopen, Amend і реальні post-rewrite mappings перевірені. InteractiveRebase **32 pass**, нуль skips (`/tmp/git-manager-revision10-rebase-final-detailed.log`). Review виявив duplicate break після dirty refusal: pending checkpoint тепер валідовується й використовується повторно; новий regression перевіряє одну паузу та exact final tree. Merge topology/custom exec та advanced autosquash/coalesce лишаються поза реалізацією.

## B030 — Subtree у навігації й графі

- Продовження B028: persistent Subtrees category з реальними local refs, folder icons для доведених remote subtree refs, наскрізний фільтр prefix/ref/remote і контекстні Pull/Split/Push із захопленим Record.
- Discovery існуючих native imports — cancellable asynchronous worker/cache; GUI й paint не обходять історію. Root markers — справжні parentless roots, не shallow boundary. Popup refs не змінювати.
- Folder-only subtree вибирає історію prefix; при поверненні до звичайної гілки відновити попередній path filter, зберігши ручні зміни фільтра користувачем. Не створювати фальшиві Git references.
- Статус: навігація реалізована. Точна Reset semantics та автоматичний subtree-aware Merge/Cherry-pick лишаються окремими прогалинами.
- Результат: реалізовано в `89a9109d`, SubtreeNavigation 6 pass без skips: full/squash imports, genuine refs/контекст/фільтр, Main/History root markers, late metadata reset без втрати historical selection, cache/shallow refresh із незмінними refs. Screenshots переглянуті. Raw libgit2 header відрізняє root від shallow graft; Watcher стежить за shallow. Увійшло до перевіреного пакета revision 9.
- Продовження R11 у роботі: generic Merge/Cherry-Pick мають розпізнавати subtree source та застосовувати explicit prefix; full/squash import, commit/no-commit/squash modes, native pending/Commit/Abort/reopen. Невизначена або неоднозначна subtree identity не повинна мовчки переходити до root merge. Точний SmartGit Reset досі не доведений [офіційним описом](https://docs.syntevo.com/SmartGit/Latest/Manual/GUI/Repository/Subtrees); staging-only restore не підміняє цей пункт.
- Реалізовано й перевірено R11: SubtreeIntegration **13 pass**, SubtreeWorkflow **11**, RemoteActions Sync/Pull **12**, нуль skips. GUI проходить full/squash pending Merge Commit і conflict Cherry-pick Commit/Abort, Cancel та незмінний remote при auto-push preference. Виправлено реальний stale libgit2 index після зовнішнього native resolution: pending Commit виконує checked force reload, перевіряє конфлікти й комітить actual staged blobs. Abort зберігає outside staging або відмовляє до запису; staged rename guard має --no-renames. Reset лишається відкритим.

## B031 — Git Flow remote Track і явний Start fetch

- Під час звірки Full/Light виявлено, що Track показував local topics замість cached remote-only candidates. Джерело має враховувати configured remote й буквальний custom prefix, відкидаючи local/symbolic/інший remote; лишити editable fallback із підказкою Fetch.
- Start має Configured / Fetch / No Fetch, щоб native `gitflow.<topic>.start.fetch=true` не заважав явному локальному offline start. Лише явний вибір додає --fetch/--no-fetch; існуюча конфігурація й finish/recovery contract незмінні.
- Статус: завершено в `626c28f1`. GitFlowRemoteStart 7 pass без skips: Full/Light, custom literal prefix/remote й remote-only decoys, actual Track/upstream, явний Fetch та No Fetch поверх протилежної конфігурації. GitFlowSequentialRecovery 6 pass після інтеграції; finish/recovery contract збережений.

## B032 — Довготривалий Split checkpoint і ручний GC

- Follow-up після поточного етапу: target tree після conflict resolution зберігається checkpoint JSON та звичайними native Git references/reflogs. Окремо перевірити forced reflog expire/prune під час довгої Split pause; Git GC не вважає довільний JSON коренем досяжності.
- За підтвердженої втрати об'єктів додати private tree anchor ref із перевіреним owner nonce й terminal cleanup. Звичайні Split/reopen/Restore/Abort fixtures не є доказом recovery після ручного aggressive GC.
- Статус: припущення для окремого native probe; не відтворена поточна помилка і не блокер звичайного сценарію цього етапу.

## B033 — Primary Commit під час чистої native pause

- Follow-up інтеграції: перевірити реальну кнопку Commit після останньої Split piece та на Edit pause без staging: вона має відкривати recovery. Branch → Continue Rebase є окремим входом. Початкове source-review припущення про legacy disabled state потребувало runtime-підтвердження.
- Додати точкову UI-перевірку enabled state; не обмежуватися прямим викликом focusPanel, який обходить QAction. Також звірити видимість повідомлення про prepared staging після невдалого Split Abort: prefix може перекриватися native output.
- Статус: перевірено в R10, помилка не підтвердилася. DetailView::isCommitEnabled() перевіряє валідний repository, а не кнопку прихованого composer. NativeHistoryRoutes **8 pass**: реальний toolbar click і QAction з меню відкривають native recovery у двох чистих pause; Continue зберігає tree/private bytes і не робить Push. Abort із HEAD.lock зберігає preparation diagnostic, після зняття lock успішно повторюється. Branch lock первинної fixture не спричиняв помилки, бо та гілка вже мала original OID; замінено правильним HEAD.lock. Production commit-enable/output логіку не змінювали.

## B034 — Автоматизація Bisect

- Продовження B027/parity: реальний Bisect Run з явним review команди, native exit semantics, видимим output, асинхронним виконанням і Stop без неявного Reset. Try Commit — лише після перевірки точного значення в офіційній документації.
- Статус: реалізовано й перевірено в R11. Native Git state залишається джерелом істини; fixtures тільки в тимчасових репозиторіях.
- Результат Bisect: `bb7bf9cc`, **27 pass**, нуль skips (`/tmp/git-manager-revision11-bisect-detailed.log`). Реальні програми/argv, 0/125/126/127/128, failed start/crash/dirty output, process-tree Stop, honest ambiguous search, actual Try OID, external identical session restart, linked worktree та UI Cancel перевірені. Try marker прив'язаний до Unix identity конкретного BISECT_START; native Run/Mark/Reset лишаються джерелом search state. До пакета R11 ще не включено на момент цього запису.

## B035 — Hide View та окреме вікно Output

- Window reference `111319` підтверджує Hide View із поверненням через Focus. Окремий Output зі збереженням того самого журналу й поверненням у workspace — розширення чинного пункту parity-таблиці; screenshot сам по собі не доводить окремого SmartGit Output. Не ламати 4/3 секції Main/History, Maximize/Restore, зміну репозиторію та повторне відкриття.
- Статус: реалізовано й перевірено R11. WorkspacePanels **7 pass** + фінальна root coverage **4**, чинний Workspace focus/maximize/navigation/output **19**; нуль skips. Hide Files звільняє порожні containers, History metadata повертаються; inactive Attach очищає hidden flag правильного owner. Output використовує той самий LogModel, forwarding cancel/copy/live updates і збереження mode/geometry. Первинні focus failures — offscreen parent activation у fixture, production focus logic не змінена. Screenshot QA виявила pending root splitter relayout: перед grab тепер чекаємо hidden-child size 0 та суцільного visible coverage; оновлені Main/History зображення переглянуті, порожньої області немає.

## Прямі правки користувача — пріоритет після зауваження про Git Flow

Другорядні розширення припинено; спершу наступні щоденні сценарії та UI. Зелений тест внутрішніх properties не замінює видимого підпису й натискання справжньої кнопки.

Набір **B036–B044** реалізований у `67dcbe1c` та включений до перевіреної **revision 11**. Пакет пройшов реальний запуск і apt simulation 10→11; переданий для особистої перевірки. Схвалення користувачем і повна ціль 0.3 ще відкриті.

### B045 — Create merge commit має створювати merge-коміт

- Початкове припущення про ігнорування Advanced message не підтвердилось: поля синхронізовані. Temp-repo UI перевірка відтворила справжню причину: Create merge commit із Configured FF робить fast-forward і лишає старе повідомлення feature-коміту. Обидва Merge rows відмовили, обидва Squash rows пройшли (`/tmp/git-manager-finish-audit.log`).
- Виправлення: Strategy default для видимої Merge-стратегії передає no-ff, explicit Advanced FF choices зберігаються. Backend Configured semantics без UI не змінені. Перевірити реальні повідомлення й кількість parents для Merge/Squash через видимі radio, потім оновити пакет.
- Результат: FlowFinishOptions **13 pass**, включно з чотирма actual UI Merge/Squash × main/Advanced messages і exact parent count; Full/Light primary roundtrip **4 pass**, без skips. Логи `/tmp/git-manager-r12-{finish,primary}.log`. Виправлено в `ec554c9a`; перевірений запуском пакет **revision 12** передано користувачеві.

### B036 — Простий контекстний Git Flow

- У feature видима primary дія Finish Feature або Integrate configured parent; на base — Start Feature. Загальний підпис Git Flow не пояснював дію, хоча context визначався.
- Нові оригінали `.reference/Screenshot_20261023_194301.png`, `194351`, `194408`, `194428`, `194448`: компактні Start (name/base), Configure (Light/Full і лише потрібні поля), Integrate (Merge/Rebase/Fetch), Finish (merge/squash/rebase, message, delete local/fetch/delete remote). Advanced згорнутий, без загальної перевантаженої форми операцій.
- Реальні fetch/integrate/finish/remote cleanup, а не візуальні checkbox. Fetch+Integrate приносить нові remote parent commits у feature; конфлікт, Abort і cleanup retry показують фактичний стан. Статус: реалізовано й перевірено R11 — FlowToolbar 11 pass, backend 9, sequential recovery 6; після фінального compact layout/radio — Full/Light roundtrip 4 pass і перегляд восьми форм. Захищені fast-forward/remote lease, no unintended push; особисте схвалення користувача ще очікується.

### B037 — Discard на основній панелі

- `.reference/Screenshot_20261023_194655.png`: окрема конфігурована кнопка Discard біля Stage/Unstage, не лише пункт у віддаленому меню. Підтвердження до втрати вибраних staged/Working changes; інші файли й staging зберігаються.
- Статус: реалізовано й перевірено R11 — DiscardSelection 4 pass, без skips. Actual toolbar Cancel/Accept, literal selected path, незмінність стороннього staging/Working/untracked та HEAD, збереження custom toolbar після reopen.

### B038 — Меню кнопок та окремі команди

- ПКМ кнопки з dropdown відкриває її список дій. Пункти dropdown мають іконки; окремі команди можна розмістити як самостійні toolbar-кнопки без dropdown. ПКМ порожнього toolbar лишає Compact Mode/Configure Toolbar.
- Статус: реалізовано й перевірено R11 — ToolbarMenus 6 pass: actual ПКМ Fetch/Sync/Apply/Flow з іконками, standalone commands без dropdown, persistence та explicit-order Sync на bare remote. Flow menu визначається також через defaultAction; ephemeral stash прив'язаний до OID.

### B039 — About та Support Us

- Виправити старий брендинг About: іконка git-fork, назва Git Manager, фактична версія/build, власний changelog; походження й ліцензії Gittyup/GitAhead зберігаються.
- Support Us прибрати, включно з прихованим Donate в updater. Статус: реалізовано; About і власний changelog переглянуті на screenshot, стару сторінку документації з Donate замінено.

### B040 — Чіткі Merge та Checkout glyphs

- Merge не має виглядати як Create Branch: два входи сходяться в один напрямок зі стрілкою. Checkout має окрему стрілку переходу, включно з меню. Інші іконки не перегенеровувати.
- Статус: реалізовано; CommandIcons 4 pass, palette/DPR sheet і toolbar переглянуті.

### B041 — Видалити Plugins

- Нова пряма вказівка скасовує попереднє рішення залишити Plugins. Видалити сторінки, discovery/framework, script assets/docs/install rules. Корисні whitespace/line-length checks перенести в базовий C++ Diff, без нового plugin framework; Lua тем/лексерів/конфігурації не належить цій вимозі.
- Статус: реалізовано й перевірено R11 — DiffChecks 5 pass. Added-only diagnostics, Unicode/CRLF byte ranges/fix, налаштування й відсутність Plugins UI. Приватні Scintilla headers не потрапляють у Options.

### B042 — Видалити External Diff та External Merge

- Пряма вказівка користувача замінює всі попередні побажання щодо їхнього конфіга: прибрати налаштування, меню й виклики; лишити вбудовані diff та Conflict Solver. Звичайний external editor/file manager/terminal не є зовнішнім diff/merge.
- Статус: реалізовано й перевірено R11: SettingsDialog 9 pass (із геометрією), tools rows прибрані, звичайні editor/file-manager/terminal збережені; builtin Conflict Solver перевірений у Workspace.

### B043 — Файлові фільтри в заголовку Files

- Скріншоти користувача `у-нас.png` і `у-референсі.png`: Subdirectories/Unchanged/Unversioned/Ignored/Assume-Unchanged/Skipped мають бути inline кнопками біля text filter, з власними іконками, checked state та tooltip. Не ховати щоденне керування лише в меню.
- Статус: реалізовано й перевірено R11. Actual header buttons змінюють чинний persisted state, presentation не змінює staging; Main/History та вузька History переглянуті. Використано createFileFilterActions, без дублювання логіки.

### B044 — Стабільна геометрія загальних налаштувань програми

- Уточнення користувача: це **конфіг програми**, Settings/Options. Вікно не повинно стрибати від сторінки чи її вмісту. Git Flow має власні надані скріншоти й окреме компактне компонування. Причина загального конфіга підтверджена: current-page-only sizeHint + currentChanged→adjustSize у SettingsDialog/ConfigDialog; повторний adjustSize на show.
- Статус: реалізовано й перевірено R11. SettingsDialog зберігає вибраний розмір після перемикання сторінок і hide/show; сторінки в scroll area, вікно залишається resizable. Окремий Git Flow не підміняє цю правку.
