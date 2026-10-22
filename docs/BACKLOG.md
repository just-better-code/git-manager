# Вхідні репорти

Нові репорти користувача записувати сюди, не перериваючи поточний етап. Брати їх після завершення етапу; терміново перемикатися лише за явною вказівкою користувача.

Завершений етап: усі stash у дереві й погоджені B001–B007; доставлено Alpha 1 revision 2. Користувач окремо дозволив паралельну роботу субагентів. Збірки, перевірки та пакування координуються централізовано, без одночасного запису кількох збірок у `build/release`. Загальна ціль лишається активною; завершення цих пунктів не є схваленням усього продукту.

Етап після `83f81023` завершений у Alpha 1 revision 3: частковий Stage/Unstage блоків безпосередньо в side-by-side та B008 Undo Last Commit. Збереження решти staging, working bytes і staging інших файлів підтверджене цільовими temp-repo перевірками. Display patch не використовується для запису index.

Під час етапу користувач явно пріоритезував B008 — Undo Last Commit. Його реалізовано третім субагентом паралельно зі Stage/Unstage. Пакет `build/packages/git-manager_0.2.0~alpha.1-3_amd64.deb` пройшов runtime/launcher/engine та simulated apt upgrade revision 2→3. На цьому етапі нові B009–B011 були додані в чергу; їх завершення описане нижче. Весь продукт ще не схвалений користувачем.

Пакет `build/packages/git-manager_0.2.0~alpha.1-2_amd64.deb` пройшов runtime/launcher/engine та simulated apt upgrade revision 1→2. Усі B001–B007 увійшли до цього пакета.

Етап B009–B012 після `38c6571d` завершений окремими комітами: Flow `3f9d8a4b`, граф Merge/Rebase `f1a05451`, remote workflow `b86a9bfc`, block actions `1f30a403`. Загальний пакет revision 4 пройшов runtime/launcher/engine і simulated apt upgrade 3→4; наданий користувачеві для перевірки. Усі записи перевіряються лише на тимчасових repositories/local bare remotes. Загальна ціль ще не схвалена.

Етап після `cf33e42c` завершений: групи/пошук репозиторіїв `673a5bdc`, Flow finish options/recovery `a64b9782`, вибірковий stash і rename за OID `f95311ad`, three-way Index Editor navigation/overview `47d0af65`. RepositoryGroups 4 pass, IndexEditorNavigation 5 pass + фінальний screenshot slot 3 pass, FlowFinishOptions 9 pass (решта) + 3 pass (виправлений UI fixture), legacy GitFlow 14 pass, SelectiveStash 13 pass, цільовий Workspace 7 pass. Код і screenshots перевірені; до проміжного пакета ще B013–B014. Фінальна версія повного гола — 0.3 за уточненням користувача. Типові Flow-параметри підтверджуються локальною документацією pinned engine; окремого референсу finish options немає.

## B013 — Простий вибір зовнішнього Diff/Merge

- Репорт: `.reference/Screenshot_20261022_212329.png`, revision 4. Detected Tools показує не встановлені/недоступні програми, які не можна вибрати. Нижня частина з Use for Diff / Advanced / User Defined Tools лишається надто складною.
- Вимога: показувати доступні програми; зліва radio для поточного інструмента, arguments редагуються безпосередньо в кожному рядку. Власна команда вмикається явним checkbox `Use custom` / `Allow custom`. Не зберігати поточну складну нижню конфігурацію. Потреба стосується окремих Diff і Merge (раніше було два поля).
- Статус: у роботі після завершення попереднього етапу. Власні збережені команди/arguments мають пережити міграцію. Built-in fallback зберегти.

## B014 — Заміна пробілів у назвах гілок

- Пряме побажання користувача: опція в конфігурації для заміни пробілів заданим символом при іменуванні гілки, як у SmartGit.
- Реалізувати явне вмикання й налаштовуваний replacement (типовий приклад `-`); охопити звичайне створення/перейменування гілок і Git Flow. Залишити кінцеву перевірку коректності Git ref, не змінювати вже наявні гілки або префікси приховано.
- Статус: у роботі після завершення попереднього етапу, паралельно з B013 в окремих файлах. Окремого скриншота опції немає; точний вигляд не припускати.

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
