-- Script half of guitest/shop_demo.xml. The goods are the game's own data,
-- a plain table; the list only knows how many there are and asks for a row
-- to be filled when it scrolls into sight.

Shop = {
	goods = {},
	current = -1,	-- the selected good, from 0
	plain = Color(1, 1, 1, 1),
	marked = Color(0.84, 0.9, 1, 1),

	kinds = { "Sword", "Shield", "Potion", "Scroll", "Ring", "Helmet", "Bow", "Arrow" },
	words = { "rusty", "fine", "blessed", "ancient", "heavy", "light", "elven", "cursed" },

	-- the slot behind the icon takes the bright colour, the name the dark
	-- one, which reads on the white row; `share` is out of 100
	rarities = {
		{ name = "Common",    share = 50, slot = Color(0.72, 0.72, 0.72, 1), text = Color(0.33, 0.33, 0.33, 1), price = 1 },
		{ name = "Uncommon",  share = 25, slot = Color(0.36, 0.78, 0.36, 1), text = Color(0.12, 0.48, 0.12, 1), price = 4 },
		{ name = "Rare",      share = 15, slot = Color(0.3, 0.55, 0.98, 1),  text = Color(0.1, 0.32, 0.78, 1),  price = 15 },
		{ name = "Epic",      share = 7,  slot = Color(0.7, 0.4, 0.95, 1),   text = Color(0.48, 0.18, 0.72, 1), price = 60 },
		{ name = "Legendary", share = 3,  slot = Color(1.0, 0.62, 0.15, 1),  text = Color(0.78, 0.4, 0.0, 1),   price = 300 },
	},
	damages = { "Physical", "Fire", "Frost", "Lightning", "Poison", "Arcane" },
	trees = { "Warrior", "Ranger", "Mage", "Rogue", "Cleric" },
}

local function status(text)
	to_label(gui:find("Shop.Status")).text = text
end

-- the same goods every run
local function random(n)
	return math.random(n)
end

local function pickRarity()
	local roll = random(100)
	for _, rarity in ipairs(Shop.rarities) do
		if roll <= rarity.share then return rarity end
		roll = roll - rarity.share
	end
	return Shop.rarities[1]
end

-- 12345 copper is 1 gold, 23 silver, 45 copper: 100 copper to a silver,
-- 100 silver to a gold
function Shop.coins(copper)
	return copper // 10000, (copper // 100) % 100, copper % 100
end

function Shop.load(pane)
	math.randomseed(2026)
	for i = 1, 10000 do
		local kind = Shop.kinds[(i - 1) % #Shop.kinds + 1]
		local rarity = pickRarity()
		Shop.goods[i] = {
			kind = kind,
			name = kind .. " #" .. i,
			description = rarity.name .. ", " .. Shop.words[random(#Shop.words)] .. " " .. string.lower(kind),
			rarity = rarity,
			damage = Shop.damages[random(#Shop.damages)],
			tree = Shop.trees[random(#Shop.trees)],
			price = rarity.price * (50 + random(950)),
		}
	end
	local list = to_virtuallist(pane:find("Goods"))
	pane:setTarget(list)
	list.itemCount = #Shop.goods
	Shop.list = list
	to_label(gui:find("Shop.Windows")).text = list.shownCount .. " rows in sight; the list holds windows for these only"
end

local function coin(row, name, count, shown)
	row:find("Price." .. name .. "Icon").visible = shown
	local label = to_label(row:find("Price." .. name))
	label.visible = shown
	label.text = tostring(count)
end

-- index counts from 0, the table from 1
function Shop.bind(index, row)
	local good = Shop.goods[index + 1]
	if not good then return end
	local name = to_label(row:find("Name"))
	name.text = good.name
	name.forecolor = good.rarity.text
	to_label(row:find("Description")).text = good.description
	to_imagebox(row:find("Slot")).backcolor = good.rarity.slot
	to_imagebox(row:find("Icon")).image = good.kind
	to_imagebox(row:find("DamageIcon")).image = "Damage" .. good.damage
	to_label(row:find("Damage")).text = good.damage
	to_imagebox(row:find("TreeIcon")).image = "Tree" .. good.tree
	to_label(row:find("Tree")).text = good.tree

	-- a coin shows from the largest one the price has
	local gold, silver, copper = Shop.coins(good.price)
	coin(row, "Gold", gold, gold > 0)
	coin(row, "Silver", silver, gold > 0 or silver > 0)
	coin(row, "Copper", copper, true)

	-- the row panel is opaque: the selected good tints its own row
	row.backcolor = index == Shop.current and Shop.marked or Shop.plain
end

local function priceText(copper)
	local gold, silver, rest = Shop.coins(copper)
	local parts = {}
	if gold > 0 then parts[#parts + 1] = gold .. "g" end
	if gold > 0 or silver > 0 then parts[#parts + 1] = silver .. "s" end
	parts[#parts + 1] = rest .. "c"
	return table.concat(parts, " ")
end

function Shop.selected(index)
	local before = Shop.current
	Shop.current = index
	Shop.list:refreshItem(before)
	Shop.list:refreshItem(index)
	if index < 0 then
		status("nothing selected")
	else
		local good = Shop.goods[index + 1]
		status("selected: " .. good.name .. " (" .. good.rarity.name .. ")")
	end
end

function Shop.picked(index)
	local good = Shop.goods[index + 1]
	status("picked: " .. good.name .. " for " .. priceText(good.price))
end
